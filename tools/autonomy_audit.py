"""Measure translated block use on both sides of the 41 trace pairs and 24 roster matches.

Build wwf_engine first. The full pass also runs check_anim_coverage. Run from any directory.
Raw profiles and a per-address ledger go in build/autonomy. --summarize-only reuses a completed run.
--static-only inventories generated code and the executable's registered entries without running a frame.
--auto-seeds N runs N reproducible input streams, independent of CTest and of the roster bench.
--extend N also measures those streams, a legal secret-screen input, cabinet service and a full match.
"""
import argparse
import collections
import concurrent.futures
import csv
import hashlib
import json
import random
import re
import subprocess
from pathlib import Path

from gameplay_inventory import FIGHTERS, MODES, block_class, cmake_tools, scenario_commands
from phase_profile import FIGHT, ROOT, SERVICE, routine_index


def profile_scenario(build, out, name, command):
    ref = out / (name + '.trace')
    for side in ('reference', 'native'):
        cmos = out / (name + '.' + side + '.cmos')
        cmos.unlink(missing_ok=True)
        args = [*command, '--original-blocks', out / (name + '.' + side), '--cmos', cmos]
        if side == 'reference':
            args = [a for a in args if a != '--video-crosscheck']
            args.extend(['--no-natives', '--trace', ref])
        else:
            args.extend(['--compare-trace', ref, '--gameplay-blocks', out / (name + '.gated')])
        log = out / (name + '.' + side + '.log')
        with log.open('w') as stream:
            subprocess.run(args, cwd=build, stdout=stream, stderr=subprocess.STDOUT, check=True)
    print(name, 'matched', flush=True)


def addresses(path):
    return {int(line.split()[0], 16) for line in path.read_text().splitlines()}


def executable(build):
    windows = build / 'wwf_engine.exe'
    return windows if windows.exists() else build / 'wwf_engine'


def matrix_profiles(build):
    directory = build / 'tests' / 'benches'
    return {name: [directory / (name + ext) for ext in ('.reference-blocks', '.original-blocks', '.game-blocks')]
            for name in (f'{fighter}_{mode}' for fighter in FIGHTERS for mode in MODES)}


def autoplay(build, out, owners, count, jobs):
    out.mkdir(parents=True, exist_ok=True)
    exe = executable(build)
    def play(seed):
        rng = random.Random(seed)
        players = 1 + seed % 2
        frames = 12000
        args = [exe, '--headless', str(frames), '--trace-game', '--watch', 'GAMSTATE',
                '--monkey', str(seed), '0', str(players)]
        for player in range(1, players + 1):
            frame = rng.randrange(40, 360)
            while frame < frames:
                args.extend(['--input', f'{frame},3,start{player}'])
                frame += rng.randrange(180, 800)
        name = f'seed-{seed}'
        profile_scenario(build, out, name, args)
        log = (out / (name + '.native.log')).read_text()
        states = {int(value, 16) & 0xffff for value in re.findall(r'watch GAMSTATE frame \d+ = 0x(\w+)', log)}
        return name, 4 in states

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(play, range(1, count + 1)))
    game = {addr for addr, (m, r, _) in owners.items() if block_class(m, r) == 'game'}
    for side in ('reference', 'native', 'gated'):
        union = set().union(*(addresses(out / f'{name}.{side}') for name, _ in results))
        print(side, len(union & game), 'distinct game blocks')
    print(sum(matched for _, matched in results), 'of', count, 'seeds reached a match')
    return [name for name, _ in results]


def implementation_map(build, out):
    owners = routine_index(build / 'xlat', ('DIDNT_MAKE_IT', 'FIND_HIGH_TABLE_LEVEL'))
    groups = collections.defaultdict(list)
    for addr, (module, routine, _) in sorted(owners.items()):
        groups[module, routine].append(addr)
    registry = out / 'registry.report'
    subprocess.run([executable(build), '--headless', '0', '--cmos', '', '--report', registry],
                   cwd=build, stdout=subprocess.DEVNULL, check=True)
    registered = {int(a, 16) for a in re.findall(r'^native .* at ([0-9A-F]{8})$', registry.read_text(), re.M)}
    if not registered:
        raise ValueError('empty native registry')
    generated = set()
    lengths = {}
    for path in (build / 'xlat').glob('gsp_*.c'):
        source = path.read_text()
        generated.update(int(a, 16) for a in re.findall(r'GSP_NATIVE(?:_TIMED)?\(c, 0x([0-9A-F]+)u', source))
        # A registered handler can also be a routine's entry only (no call site emits GSP_NATIVE for it): the
        # generated code has its GSP_ENTER there.
        generated.update(int(a, 16) for a in re.findall(r'GSP_ENTER\(c, 0x([0-9A-F]+)u', source))
        lengths.update((int(a, 16), int(n)) for a, n in re.findall(r'GSP_ENTER\(c, 0x([0-9A-F]+)u, (\d+)\)', source))
    if registered - generated:
        raise ValueError('registered handler absent from generated code')
    status = {}
    totals = collections.defaultdict(collections.Counter)
    with (out / 'routines.tsv').open('w', encoding='utf-8', newline='') as f:
        w = csv.writer(f, delimiter='\t', lineterminator='\n')
        w.writerow(['module', 'routine', 'class', 'first', 'blocks', 'registered_entries', 'status'])
        for (module, routine), blocks in sorted(groups.items()):
            hits = registered.intersection(blocks)
            if blocks[0] in hits:
                kind = 'entry'
            elif hits:
                kind = 'interior_only'
            else:
                kind = 'none'
            cls = block_class(module, routine)
            status[module, routine] = kind
            totals[cls][kind] += 1
            w.writerow([module, routine, cls, f'{blocks[0]:08X}', len(blocks), len(hits), kind])
    for cls, counts in sorted(totals.items()):
        print(cls, 'routine groups', dict(counts))
    return owners, status, lengths


def summarize(build, out, commands, owners, status, lengths, extra=()):
    classes = collections.defaultdict(set)
    for addr, (module, routine, _) in owners.items():
        classes[block_class(module, routine)].add(addr)
    seen = {side: set() for side in ('reference', 'native', 'gated')}
    profiles = {name: [out / (name + '.' + side) for side in seen] for name in commands}
    profiles.update(matrix_profiles(build))
    if len(profiles) != 65:
        raise ValueError('expected 41 trace pairs and 24 roster matches')
    for name in extra:
        profiles[name] = [out / (name + '.' + side) for side in seen]
    ctest_reference = set()
    for name, paths in profiles.items():
        ref, native, gated = map(addresses, paths)
        if not ref or not native or not gated <= native or (ref | native) - owners.keys():
            raise ValueError(f'{name}: inconsistent block profiles')
        if name in commands:
            ctest_reference.update(ref)
        for union, observed in zip(seen.values(), (ref, native, gated)):
            union.update(observed)
    filename = 'addresses-extended.tsv' if extra else 'addresses.tsv'
    with (out / filename).open('w', encoding='utf-8', newline='') as f:
        w = csv.writer(f, delimiter='\t', lineterminator='\n')
        w.writerow(['address', 'module', 'routine', 'class', 'entry_status', 'translated_insns', 'reference41', *seen])
        for addr, (module, routine, _) in sorted(owners.items()):
            w.writerow([f'{addr:08X}', module, routine, block_class(module, routine),
                        status[module, routine], lengths.get(addr, 0), int(addr in ctest_reference),
                        *(int(addr in group) for group in seen.values())])
    for kind, universe in sorted(classes.items()):
        print(kind, 'addresses', len(universe), 'executable blocks', len(universe & lengths.keys()),
              'reference41', len(universe & ctest_reference),
              *(f'{side} {len(universe & group)}' for side, group in seen.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-j', type=int, default=6)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--summarize-only', action='store_true')
    mode.add_argument('--static-only', action='store_true')
    mode.add_argument('--auto-seeds', type=int)
    parser.add_argument('--extend', type=int, metavar='SEEDS')
    args = parser.parse_args()
    if args.j < 1 or (args.extend is not None and args.extend < 1):
        parser.error('jobs and seed counts must be positive')
    if args.extend and (args.static_only or args.auto_seeds is not None):
        parser.error('--extend requires the baseline')
    build = ROOT / 'build' / 'engine'
    out = ROOT / 'build' / 'autonomy'
    out.mkdir(parents=True, exist_ok=True)
    owners, status, lengths = implementation_map(build, out)
    if args.static_only:
        return
    if args.auto_seeds is not None:
        if args.auto_seeds < 1:
            parser.error('--auto-seeds must be positive')
        autoplay(build, out / 'autoplay', owners, args.auto_seeds, args.j)
        return
    cmake, ctest = cmake_tools(build)
    commands = scenario_commands(build, ctest)
    exe = Path(next(iter(commands.values()))[0])
    stamp = out / 'scenarios.json'
    if not args.summarize_only:
        stamp.unlink(missing_ok=True)
        with (out / 'matrix.log').open('w') as log:
            subprocess.run([cmake, '--build', build, '--target', 'check_anim_coverage', '--parallel', str(args.j)],
                           stdout=log, stderr=subprocess.STDOUT, check=True)

    def manifest():
        matrix = matrix_profiles(build)
        bench = build / 'tests/benches' / ('bench_anim_coverage' + exe.suffix)
        digest = hashlib.sha256(bench.read_bytes())
        for paths in matrix.values():
            for path in paths:
                digest.update(hashlib.sha256(path.read_bytes()).digest())
        return {'exe_sha256': hashlib.sha256(exe.read_bytes()).hexdigest(),
                'matrix_sha256': digest.hexdigest(), 'commands': commands}

    current = manifest()
    if not args.summarize_only:
        # Start the longest scenario first so it can run alongside the short ones.
        ordered = sorted(commands, key=lambda n: int(commands[n][commands[n].index('--headless') + 1]), reverse=True)
        with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
            jobs = [pool.submit(profile_scenario, build, out, n, commands[n]) for n in ordered]
            for job in concurrent.futures.as_completed(jobs):
                job.result()
        if current != manifest():
            raise RuntimeError('engine changed while collecting profiles')
        stamp.write_text(json.dumps(current, indent=2))
    if json.loads(stamp.read_text()) != current:
        raise ValueError('the profiles do not match the current engine and scenarios')
    summarize(build, out, commands, owners, status, lengths)
    if args.extend:
        names = autoplay(build, out / 'autoplay', owners, args.extend, args.j)
        profile_scenario(build, out, 'octopus', [exe, '--headless', '1200', '--trace-game',
                         '--input', '80,12,up1+punch1+block1+spunch1+up2+punch2+block2+spunch2',
                         '--input', '92,160,down1+down2'])
        octopus = {int(address, 16) for address, name in
                   (line.split() for line in (build / 'xlat/symbols.txt').read_text().splitlines())
                   if name == 'octopus_page'}
        if len(octopus) != 1 or not octopus <= addresses(out / 'octopus.gated'):
            raise ValueError('secret-screen input did not reach octopus_page')
        extra = ['autoplay/' + n for n in names] + ['octopus']
        for name, sequence, frames in [('audit-service', SERVICE, 2050), ('audit-match', FIGHT, 5200)]:
            command = [exe, '--arcade-boot', '--headless', str(frames), '--trace-game', '--watch', 'GAMSTATE']
            for event in sequence:
                command.extend(['--input', event])
            profile_scenario(build, out, name, command)
            extra.append(name)
        summarize(build, out, commands, owners, status, lengths, extra)


if __name__ == '__main__':
    main()
