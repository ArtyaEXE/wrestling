"""Inventory the two MSVC player links and the game objects in this Ninja build."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import re
import struct
import subprocess


def link_map(build, player):
    exe = build / (player + '.exe')
    with exe.open('rb') as f:
        f.seek(0x3c)
        offset, = struct.unpack('<I', f.read(4))
        f.seek(offset)
        if f.read(4) != b'PE\0\0':
            raise ValueError(f'{exe}: missing PE header')
        f.seek(4, 1)
        timestamp, = struct.unpack('<I', f.read(4))
    report = exe.with_suffix('.map').read_text(encoding='utf8', errors='replace')
    stamp = re.search(r'^ Timestamp is ([0-9a-fA-F]+)', report, re.M)
    if report.splitlines()[0].strip() != player or not stamp or int(stamp[1], 16) != timestamp:
        raise ValueError(f'{player}: linker map does not match the EXE header')
    modules = set(re.findall(r'^ \w+:\w+\s+gsp_mod_(\w+)\s', report, re.M))
    cpu = set(re.findall(r'^ \w+:\w+\s+(gsp_\w+)\s+\w+\s+f\s+cpu\.cpp\.obj\s*$', report, re.M))
    # Translated arithmetic is compiled in the reference archive. Count the symbols
    # regardless of their object name so moving code cannot hide it from this check.
    cpu.update(re.findall(r'^ \w+:\w+\s+(gsp_(?:mpy|div|mod)[su])\s+\w+\s+f\s+', report, re.M))
    archive = bool(re.search(r'\swwf_xgame:[^\r\n]+\.obj\s*$', report, re.M | re.I))
    print(f'{player}: {len(modules)} translated modules, translated archive linked: {archive}, '
          f'CPU functions: {len(cpu)}, gsp_run linked: {"gsp_run" in cpu}')
    uses_move_steps = bool(re.search(r'\?kSteps@[^\n]+\bstrikes\.cpp\.obj\s*$', report, re.M))
    return modules, archive, cpu, uses_move_steps


def move_programs(build):
    source = (build / 'xlat' / 'moves.inc').read_text(encoding='utf8')
    table = re.search(r'const Prog kProgs\[\] = \{(.*?)\};', source, re.S)
    if not table:
        raise ValueError('linked move interpreter has no generated program table')
    rows = re.findall(r'\{0x[0-9a-fA-F]+u, \d+, \d+, (\d+), (?:true|false)(?:, \d+|, -1, \w+(?:<[\w:, ]+>)?)?\}', table[1])
    if not rows or len(rows) != table[1].count('{'):
        raise ValueError('unrecognized move program record')
    lengths = [int(value) for value in rows]
    remaining = sum(n != 0 for n in lengths)
    print(f'wwf_game moves: {len(rows) - remaining} direct, {remaining} using {sum(lengths)} instruction steps')
    return remaining


# Direct source references supplement symbols which can disappear through inlining.
SOURCE = {
    'register_file': r'(?:->|\.)r\s*(?:\[|;)',
    'stack': r'\b(?:SP\s*\]|Frame\b|save_register\s*\(|restore_register\s*\(|gsp_(?:push|pop)\s*\()',
    'process_wake': r'\b(?:PWAKE\b|sleep\s*\(|transfer_process\s*\(|create_process\b)',
}


def inventory(build, out):
    config = (build / 'CMakeCache.txt').read_text(encoding='utf8')
    linker = re.search(r'^CMAKE_LINKER:FILEPATH=(.+)$', config, re.M)[1]
    compiled = json.loads((build / 'compile_commands.json').read_text(encoding='utf8'))
    owners = {}
    for row in compiled:
        obj = Path(row['output'])
        if 'wwf_runtime.dir' in obj.parts and Path(row['file']).parent.name == 'game':
            owners[obj] = Path(row['file'])
    if not owners:
        raise ValueError('no game objects in the runtime compile commands')

    # Ask the same toolchain that produced the objects for its unresolved externals.
    # Relative arguments keep the Windows process command line short.
    refs = {obj: set() for obj in owners}
    seen = set()
    obj = None
    result = subprocess.run([linker, '/dump', '/nologo', '/symbols', *map(str, owners)],
                            cwd=build, stdout=subprocess.PIPE, check=True)
    for line in result.stdout.decode(errors='replace').splitlines():
        if line.startswith('Dump of file '):
            obj = Path(line[len('Dump of file '):])
            seen.add(obj)
        elif 'UNDEF' in line and 'External' in line:
            symbol = line.partition('|')[2].strip()
            if symbol.startswith('gsp_'):
                refs[obj].add(symbol)
    if seen != set(owners):
        raise ValueError('object symbol dump is incomplete')

    out.parent.mkdir(parents=True, exist_ok=True)
    counts = Counter()
    with out.open('w', encoding='utf8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(['source', 'external_gsp_symbols', *SOURCE])
        for obj, path in sorted(owners.items()):
            source = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', ' ', path.read_text(encoding='utf8'), flags=re.S)
            features = [bool(re.search(pattern, source)) for pattern in SOURCE.values()]
            writer.writerow([path.name, ' '.join(sorted(refs[obj])), *map(int, features)])
            counts.update(refs[obj])
            counts.update(key for key, hit in zip(SOURCE, features) if hit)
    print(f'{len(owners)} compiled game sources; number of files per dependency:')
    for name, count in sorted(counts.items()):
        print(f'  {name}: {count}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='MSVC Ninja build with /MAP and compile_commands.json')
    parser.add_argument('--require-no-cpu', action='store_true',
                        help='fail milestone acceptance if the player still links the virtual CPU')
    args = parser.parse_args()
    reference, archive, reference_cpu, _ = link_map(args.build, 'wwf_engine')
    game, game_archive, player_cpu, uses_move_steps = link_map(args.build, 'wwf_game')
    if not reference or not archive or game or game_archive:
        parser.error('translated code must be present only in the reference player')
    inventory(args.build, args.build / 'player-linkage.tsv')
    remaining_moves = move_programs(args.build) if uses_move_steps else 0
    if args.require_no_cpu:
        if 'gsp_run' not in reference_cpu:
            parser.error('reference map does not identify the expected CPU dispatcher')
        problems = []
        if player_cpu:
            problems.append('game still links CPU functions: ' + ', '.join(sorted(player_cpu)))
        if remaining_moves:
            problems.append(f'{remaining_moves} move programs still use the linked instruction interpreter')
        if problems:
            parser.error('. '.join(problems))


if __name__ == '__main__':
    main()
