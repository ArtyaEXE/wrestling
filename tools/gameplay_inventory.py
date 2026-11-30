"""Collect gameplay-only original blocks from the 41 CTest scenarios and 24 verified roster matches."""
import argparse
import collections
import concurrent.futures
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

from phase_profile import ROOT, routine_index

FIGHTERS = ('DOINK', 'RAZOR', 'TAKER', 'YOKO', 'SHAWN', 'BAM', 'BRET', 'LEX')
MODES = ('solo', 'versus', 'rumble')


def cmake_tools(build):
    cache = (build / 'CMakeCache.txt').read_text()
    cmake = Path(next(line.split('=', 1)[1] for line in cache.splitlines()
                      if line.startswith('CMAKE_COMMAND:INTERNAL=')))
    return cmake, cmake.with_name('ctest' + cmake.suffix)


def scenario_commands(build, ctest):
    data = subprocess.check_output([ctest, '--show-only=json-v1', '-R', '^natives_.*_native$'], cwd=build)
    commands = {}
    for test in json.loads(data)['tests']:
        if not test['name'].endswith('_native'):  # CTest also includes each fixture setup.
            continue
        args = iter(test['command'])
        result = [next(args)]
        for arg in args:
            if arg == '--save-state':
                next(args)
                next(args)
            elif arg in ('--report', '--cmos', '--blit-report', '--trace'):
                next(args)
            else:
                result.append(arg)
        commands[test['name'][8:-7]] = result
    if len(commands) != 41:
        raise ValueError(f'expected 41 CTest scenarios, found {len(commands)}')
    return commands


def collect(build, out, jobs):
    cmake, ctest = cmake_tools(build)
    commands = scenario_commands(build, ctest)
    executable = Path(next(iter(commands.values()))[0])
    digest = hashlib.sha256(executable.read_bytes()).hexdigest()
    def replay(item):
        name, args = item
        cmos = out / (name + '.cmos')
        cmos.unlink(missing_ok=True)
        trace = build / 'test_tmp' / (name + '_orig.trace')
        with (out / (name + '.log')).open('w') as log:
            if not trace.exists():
                trace = out / (name + '_orig.trace')
                original_cmos = out / (name + '_orig.cmos')
                original_cmos.unlink(missing_ok=True)
                subprocess.run([*args, '--no-natives', '--trace', trace, '--cmos', original_cmos],
                               cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
            subprocess.run([*args, '--gameplay-blocks', out / (name + '.game-blocks'),
                            '--cmos', cmos, '--compare-trace', trace, '--report', out / (name + '.report')],
                           cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
        print(f'{name} trace matched', flush=True)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(replay, commands.items()))
    bench_dir = build / 'tests/benches'
    matrix = [fighter + '_' + mode for fighter in FIGHTERS for mode in MODES]
    for name in matrix:
        (bench_dir / (name + '.game-blocks')).unlink(missing_ok=True)
    with (out / 'matrix.log').open('w') as log:
        subprocess.run([cmake, '--build', build, '--target', 'check_anim_coverage', '--parallel', str(jobs)],
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    sources = [*commands, *matrix]
    for name in matrix:
        shutil.copyfile(bench_dir / (name + '.game-blocks'), out / (name + '.game-blocks'))
    if hashlib.sha256(executable.read_bytes()).hexdigest() != digest:
        raise RuntimeError('engine changed during measurement')
    (out / 'runs.json').write_text(json.dumps({'executable_sha256': digest, 'runs': sources}, indent=2))


# Classify the responsibility of the original routine. Calls into a different
# subsystem have their own block addresses. Keep mixed game orchestrators in game.
MODULE_CLASSES = {'AUDIT': 'cabinet', 'ADJUST': 'cabinet', 'DCSSOUND': 'hardware',
                  # the service menu and the power-up and service self-tests
                  'MENU': 'cabinet', 'TEST': 'cabinet', 'DIAG': 'cabinet'}
CABINET = {
    'ATTRACT': {'TURN_SOUNDS_OFF_IF_NEED', 'show_operatormsg', 'creditscreen', 'show_time_date'},
    'AWARD': {'audit_icons'},
    'HSTD': set('DEC_HSR INIT_HSR PUT_HSC GET_HSC HSR_PAGE table_cmos_check INIT_HSTRING '
                'GET_HSCR PUT_SCORE_FOR_ENTRY FORM_HS_CKSUM FORM_HS_CKSUM_AND_STORE PT_ENTRY '
                'ROM_PTRS INIT_TB COPY_ENTRY VAL_TAB DO_VALIDATE CHECK_ENTRY REMOVE_ENTRY NOT_BLANK '
                'RC_BYTE RC_BYTEI RC_WORD RC_WORDI RC_LONG RC_LONGI WC_BYTE WC_BYTEI WC_WORD '
                'WC_WORDI WC_LONG WC_LONGI'.split()),
    'MENU': {'GET_CSPT', 'CS_POINT'},
    'SELECT': {'buyin_text'},
    'WRESTLE2': {'postgame_audits', 'audit_wrestler'},
}
HARDWARE = {
    'DIAG': {'READ_DIP', '_aquire_time', '_get_time', 'bcd2hex'},
    'DISPLAY': {'SPECIAL_DISPLAY_INIT'},
    'MAIN': set('AddressSet1 AddressSet2 AddressSet3 AddressSet4 InitAddresses SetAddresses '
                'RemapIO trap3_handler _AlarmClock'.split()),
    'MENU': {'_GetTime'},
    'SCREEN': {'dma_it_out'},
    'UTIL': {'display_blank', 'display_unblank'},
}


def block_class(module, routine):
    if routine.rsplit('#', 1)[-1] in CABINET.get(module, ()):
        return 'cabinet'
    if routine in HARDWARE.get(module, ()):
        return 'hardware'
    return MODULE_CLASSES.get(module, 'game')


def block_labels(xlat, owners):
    # Animation callbacks also enter through data tables, with local labels only.
    # Limit the lookup to symbols on translated entries of the same module.
    names = collections.defaultdict(list)
    for row in (xlat / 'symbols.txt').read_text().splitlines():
        address, name = row.split()
        address = int(address, 16)
        if address in owners:
            names[address].append(name)
    last, labels = {}, {}
    for address, (module, _, _) in sorted(owners.items()):
        if address in names:
            last[module] = address, min(names[address], key=lambda n: (n.startswith('__blk'), n))
        if module in last:
            start, name = last[module]
            labels[address] = name if address == start else f'{name}+0x{address - start:X}'
    return labels


def summarize(build, out):
    runs = json.loads((out / 'runs.json').read_text())['runs']
    matrix_runs = {fighter + '_' + mode for fighter in FIGHTERS for mode in MODES}
    if len(runs) != 65 or len(set(runs)) != 65 or not matrix_runs.issubset(runs):
        raise ValueError('incomplete scenario list')
    union = collections.Counter()
    scenario_blocks, matrix_blocks = set(), set()
    for run in runs:
        rows = (out / (run + '.game-blocks')).read_text().splitlines()
        if not rows:  # every block it runs is native now
            print(f'{run}: no translated gameplay blocks run')
        for line in rows:
            addr, mask = line.split()
            phase_mask = int(mask)
            if not 1 <= phase_mask <= 7:
                raise ValueError(f'{run}: invalid phase mask')
            address = int(addr, 16)
            union[address] |= phase_mask
            (matrix_blocks if run in matrix_runs else scenario_blocks).add(address)
    # HSTD loads the rank comparison through a register. Its shared return
    # and the high-score lookup follow the CMOS writer in address order.
    owners = routine_index(build / 'xlat', ('DIDNT_MAKE_IT', 'FIND_HIGH_TABLE_LEVEL'))
    labels = block_labels(build / 'xlat', owners)
    counts = collections.defaultdict(collections.Counter)
    phases = collections.Counter()
    with (out / 'inventory.tsv').open('w', encoding='utf-8', newline='\n') as report:
        print('address\tphase_mask\tmodule\troutine\tlabel\tclass', file=report)
        for addr, mask in sorted(union.items()):
            module, routine, _ = owners[addr]
            kind = block_class(module, routine)
            print(f'{addr:08X}', mask, module, routine, labels.get(addr, '-'), kind, sep='\t', file=report)
            counts[module][kind] += 1
            for bit in (1, 2, 4):
                if mask & bit:
                    phases[bit] += 1
    with (out / 'modules.tsv').open('w', encoding='utf-8') as report:
        print('module\tgame\tcabinet\thardware\tunion', file=report)
        for module in sorted({owner[0] for owner in owners.values()}):
            c = counts.get(module, collections.Counter())
            print(module, c['game'], c['cabinet'], c['hardware'], c.total(), sep='\t', file=report)
    print(f'{len(runs)} runs, {len(union)} blocks, {len(counts)} modules')
    print(f'CTest {len(scenario_blocks)}, matrix {len(matrix_blocks)}, overlap {len(scenario_blocks & matrix_blocks)}')
    print(f'screens {phases[1]}, select {phases[2]}, match {phases[4]}')
    print(dict(sum(counts.values(), collections.Counter())))
    print('inventory.tsv SHA-256', hashlib.sha256((out / 'inventory.tsv').read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build/engine')
    parser.add_argument('--out', type=Path, default=ROOT / 'build/gameplay-inventory')
    parser.add_argument('-j', type=int, default=6)
    parser.add_argument('--summarize-only', action='store_true', help='reuse a completed set of 65 profiles')
    args = parser.parse_args()
    build, out = args.build.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if not args.summarize_only:
        (out / 'runs.json').unlink(missing_ok=True)
        collect(build, out, args.j)
    summarize(build, out)


if __name__ == '__main__':
    main()
