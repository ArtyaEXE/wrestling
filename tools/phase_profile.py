"""Measure the original ASM still executed by the arcade port in five phases, from POST through a match.

Run after a Release build: python tools/phase_profile.py
Raw block counts, per-frame state checks and the Markdown summary go in build/phase-profile/.
"""
import argparse
import collections
import hashlib
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIGHT = ['1500,10,punch1', '1800,5,coin1', '1830,5,coin1', '1900,5,start1',
         '2300,5,punch1', '2600,5,punch1', '2900,5,punch1', '3000,2200,right1',
         '3000,2200,punch1,10', '3005,2200,kick1,14', '4000,600,spunch1,22', '4600,600,skick1,26']
SERVICE = ['1500,10,punch1', '1710,8,test', '1860,5,down1', '1900,5,punch1']
# Half-open intervals. Skip the mixed frames that switch from POST to attract and into selection.
PHASES = [('boot', 'Загрузка и самотест', 0, 1500, None), ('service', 'Сервисное меню', 1740, 2050, 65535),
          ('attract', 'Аттракт и экраны', 1501, 1903, 1), ('select', 'Выбор бойца', 1904, 2331, 2),
          ('pregame', 'Аттракт и экраны', 2332, 2613, 3), ('progress', 'Аттракт и экраны', 2614, 2916, 9),
          ('match', 'Матч', 3000, 5200, 4)]


def measure(exe, out):
    def run(name, start, end, inputs, options):
        cmos = out / (name + '.cmos')
        cmos.unlink(missing_ok=True)
        args = [exe, '--arcade-boot', '--headless', str(end), '--cmos', cmos, '--report', out / (name + '.report')]
        if start:
            args += ['--start-state', str(start), out / f'{start}.state']
        for event in inputs:
            args += ['--input', event]
        with (out / (name + '.log')).open('w') as log:
            subprocess.run(args + options, cwd=exe.parent, stdout=log, stderr=subprocess.STDOUT, check=True)

    # The same deterministic input drives snapshots and measured segments. No pokes or forced program counters.
    run('prepare-attract', 0, 1502, FIGHT, ['--save-state', '1501', out / '1501.state'])
    run('prepare-fight', 1501, 3001, FIGHT, ['--snapshot', '1904', out / '1904.state',
                                              '--save-state', '3000', out / '3000.state'])
    run('prepare-screens', 1904, 2615, FIGHT, ['--snapshot', '2332', out / '2332.state',
                                               '--save-state', '2614', out / '2614.state'])
    run('prepare-service', 1501, 1741, SERVICE, ['--save-state', '1740', out / '1740.state'])
    for name, _, start, end, state in PHASES:
        options = ['--original-blocks', out / (name + '.blocks')]
        if state is not None:
            options += ['--frame-report', out / (name + '.frames'), '--expect-gamestate', str(state)]
        run(name, start, end, SERVICE if name == 'service' else FIGHT, options)
        if state is not None:
            rows = [line.split()[:2] for line in (out / (name + '.frames')).read_text().splitlines()
                    if line and line[0].isdigit()]
            if rows != [[str(frame), str(state)] for frame in range(start, end)]:
                raise ValueError(f'{name}: game state changed inside the measured window')


def routine_index(xlat, extra_entries=()):
    # Use callable/process entries, not each named inner loop as a separate routine.
    # Keep the spelling from the linker, including scoped assembly labels.
    entries = collections.defaultdict(dict)
    symbols = collections.defaultdict(list)
    for line in (xlat / 'symbols.txt').read_text().splitlines():
        address, name = line.split()
        symbols[name.lower()].append((int(address, 16), name))
    wanted = {name.lower() for name in extra_entries}
    for source in (ROOT / 'third_party/orig').glob('*.ASM'):
        for line in source.read_text(encoding='latin1').splitlines():
            line = line.split(';')[0]
            if line.startswith('*'):
                continue
            for pattern in (r'^\s*(?:SUBRP?|FCALL|JSRP|CALLA|CALLR|CREATE0)\s+([\w$?]+)',
                            r'^\s*CREATE\s+[^,]+,\s*([\w$?]+)'):
                match = re.match(pattern, line, re.I)
                if match:
                    wanted.add(match[1].lower())
            exports = re.match(r'^\s*\.def\s+(.+)', line, re.I)
            if exports:
                wanted.update(n.strip().lower() for n in exports[1].split(','))
    code = {}
    for path in xlat.glob('gsp_*.c'):
        module = path.stem[4:]
        text = path.read_text()
        blocks = {int(a, 16) for a in re.findall(r'^    case 0x([0-9A-F]+)u:', text, re.M)}
        if not blocks:
            continue
        code.update(dict.fromkeys(blocks, module))
        # Expanded macro calls include local subroutines with assembler-generated scopes.
        wanted.update(n.lower() for n in re.findall(r'/\* call[ar]\s+([\w$?#:]+)\s*\*/', text, re.I))
    for name in sorted(wanted):
        for address, spelling in symbols.get(name, ()):
            if address in code:
                entries[code[address]].setdefault(address, spelling)
    owners = {}
    for module in set(code.values()):
        routine = '(вход не определён)'
        for address in sorted(a for a, m in code.items() if m == module):
            routine = entries[module].get(address, routine)
            owners[address] = (module, routine, address in entries[module])
    return owners


def summarize(exe, out):
    owners = routine_index(exe.parent / 'xlat')
    result = [f'SHA-256 Release-сборки — `{hashlib.sha256(exe.read_bytes()).hexdigest()}`.']
    for title in dict.fromkeys(phase[1] for phase in PHASES):
        blocks = collections.Counter()
        modules, distinct, routines, calls = (collections.Counter() for _ in range(4))
        windows = []
        for name, group, start, end, _ in PHASES:
            if group != title:
                continue
            windows.append(f'{start}–{end - 1}')
            rows = (out / (name + '.blocks')).read_text().splitlines()
            if not rows:
                raise ValueError(f'{name}: empty original block profile')
            for line in rows:
                addr, visits, _ = line.split(maxsplit=2)
                blocks[int(addr, 16)] += int(visits)
        for addr, count in blocks.items():
            module, routine, entry = owners[addr]
            distinct[module] += 1
            modules[module] += count
            routines[module + '::' + routine] += count
            if entry:
                calls[module + '::' + routine] += count
        result += ['', f'### {title}', '', f'Кадры {", ".join(windows)}, различных блоков {len(blocks)}, '
                   f'исполнений блоков {sum(modules.values())}.', '',
                   'Модули (различные блоки / исполнения) — ' +
                   ', '.join(f'{m} ({distinct[m]}/{n})' for m, n in modules.most_common()) + '.',
                   '', '| Подпрограмма | Исполнения её блоков | Подпрограмма | Исполнения её входа |',
                   '|---|---:|---|---:|']
        hot, frequent = routines.most_common(20), calls.most_common(20)
        for i, (routine, count) in enumerate(hot):
            other, visits = frequent[i] if i < len(frequent) else ('—', 0)
            result.append(f'| `{routine}` | {count} | `{other}` | {visits} |')
    (out / 'summary.md').write_text('\n'.join(result) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build/engine')
    parser.add_argument('--out', type=Path, default=ROOT / 'build/phase-profile')
    args = parser.parse_args()
    build, out = args.build.resolve(), args.out.resolve()
    exe = build / ('wwf_engine.exe' if (build / 'wwf_engine.exe').is_file() else 'wwf_engine')
    out.mkdir(parents=True, exist_ok=True)
    measure(exe, out)
    summarize(exe, out)


if __name__ == '__main__':
    main()
