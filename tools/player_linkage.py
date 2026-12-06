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


# The virtual machine, in three parts, and the API its headers hand out. A milestone check must
# find none of them in the player. The map names the object that defines every symbol, so an
# inlined copy of gsp_rd/gsp_ld/gsp_plain_ram in a game object is found by its name as well.
CPU_CORE = ('engine/src/machine/cpu.cpp', 'engine/src/machine/machine.cpp',
            'engine/src/core_machine.cpp', 'engine/src/machine/no_translated_modules.cpp')
# The native layer's game-side registrations (probes, the input words, register_all) live in
# engine/src/game/native_registry.cpp and game/waits.cpp since the standalone front-end; the CPU-side
# dispatcher and its registry stay in cpu.cpp, which the CPU core list already rejects.
NATIVE_LAYER = ()
MAP_LINE = re.compile(r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+[0-9a-fA-F]{16}\s+([a-z ]*?)\s+(\S+\.obj)\s*$',
                      re.M)

# A working label for reports, not a verdict: cabinet code is out of the game's acceptance, the
# attract and record screens are kept (TODO: their continuations are part of the game path).
SERVICE_SOURCE = re.compile(r'^(?:cabinet|coin|credit|audit|cmos|alarm|adjust|cost|date|boot|selftest|service)', re.I)
ATTRACT_SOURCE = re.compile(r'^(?:attract|select_|high_score|score_attract|initials|ending|celebration|'
                            r'champion|progress_|special_screens|dcs_logo|match_intro|match_choice|'
                            r'match_prompt|text_render|demo)', re.I)


def source_kind(source):
    """'cpu' or 'native' for the virtual machine, 'player' for a game-side adapter in src/machine."""
    source = source.replace('\\', '/')
    if any(source.endswith(name) for name in CPU_CORE):
        return 'cpu'
    if any(source.endswith(name) for name in NATIVE_LAYER):
        return 'native'
    if '/engine/src/machine/' in source:
        return 'player'
    return ''


def object_sources(build):
    """Object file name -> the source paths compiled into it."""
    sources = {}
    for row in json.loads((build / 'compile_commands.json').read_text(encoding='utf8')):
        name = row['output'].replace('\\', '/').split('/')[-1]
        sources.setdefault(name, set()).add(row['file'].replace('\\', '/'))
    return sources


def object_kind(obj, sources):
    """'cpu', 'native' or 'player' for a linked object; '' for game code and ambiguous names."""
    candidates = sources.get(obj)
    if not candidates:
        return ''
    kinds = {source_kind(source) for source in candidates}
    return kinds.pop() if len(kinds) == 1 else ''


def object_source(obj, sources):
    candidates = sources.get(obj)
    return sorted(candidates)[0] if candidates and len(candidates) == 1 else ''


def map_symbols(build, player):
    """(name, kind, object) for every symbol the linker map defines, and the linked objects."""
    report = (build / (player + '.map')).read_text(encoding='utf8', errors='replace')
    rows = [(name, 'function' if 'f' in flags.split() else 'data', obj)
            for name, flags, obj in MAP_LINE.findall(report)]
    return rows, {obj for _, _, obj in rows}


def bucket(source):
    name = source.replace('\\', '/').split('/')[-1]
    if SERVICE_SOURCE.match(name):
        return 'service'
    if ATTRACT_SOURCE.match(name):
        return 'attract'
    return 'gameplay'


def machine_report(build, refs, out):
    """What keeps the virtual machine in the player: objects, symbols and the files that use them."""
    sources = object_sources(build)
    symbols, objects = map_symbols(build, 'wwf_game')
    kinds = {obj: object_kind(obj, sources) for obj in objects}
    groups = {kind: sorted(obj for obj, value in kinds.items() if value == kind)
              for kind in ('cpu', 'native', 'player')}
    model_objects = set(groups['cpu']) | set(groups['native'])
    # Only the CPU API matters by name: the machine objects' internal C++ symbols come with the
    # objects, which the object check already covers.
    api = [(name, kind, obj) for name, kind, obj in symbols if name.startswith('gsp_')]
    holders = {}
    for source, used in refs.items():
        for name in used:
            holders.setdefault(name, []).append(source.name)
    by_name = {}
    for name, kind, obj in api:
        entry = by_name.setdefault(name, {'kind': kind, 'objects': set(), 'model': False})
        entry['objects'].add(obj)
        entry['model'] = entry['model'] or obj in model_objects
    rows = []
    for name, entry in sorted(by_name.items()):
        files = sorted(set(holders.get(name, [])))
        counts = Counter(bucket(name_file) for name_file in files)
        owners = sorted(entry['objects'])
        rows.append([name, entry['kind'], 'model' if entry['model'] else 'inlined', len(owners),
                     object_source(owners[0], sources), len(files), counts['gameplay'], counts['attract'],
                     counts['service'], ' '.join(owners[:8]), ' '.join(files)])
    out.parent.mkdir(parents=True, exist_ok=True)
    with out.open('w', encoding='utf8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(['symbol', 'kind', 'form', 'objects', 'source', 'referrers', 'gameplay', 'attract',
                         'service', 'owners', 'files'])
        writer.writerows(rows)
    print(f'wwf_game CPU core objects: {len(groups["cpu"])}' +
          (f' ({", ".join(groups["cpu"])})' if groups['cpu'] else ''))
    print(f'wwf_game native layer objects: {len(groups["native"])}' +
          (f' ({", ".join(groups["native"])})' if groups['native'] else ''))
    print(f'wwf_game machine-side players: {len(groups["player"])} (game adapters in src/machine, not the CPU)')
    model_names = [row[0] for row in rows if row[2] == 'model']
    inline_names = [row[0] for row in rows if row[2] == 'inlined']
    print(f'wwf_game machine model symbols: {len(model_names)}, inlined API copies: {len(inline_names)}')
    for name, kind, form, objects, source, count, gameplay, attract, service, owners, files in rows:
        print(f'  {name:<26} {kind:<8} {form:<8} copies {objects:>3}  refs {count:>3} '
              f'(gameplay {gameplay}, attract {attract}, service {service})')
    print(f'machine dependency report: {out}')
    return groups['cpu'], groups['native'], model_names, inline_names, rows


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
    return {path: symbols for path, symbols in ((path, refs[obj]) for obj, path in owners.items()) if symbols}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='MSVC Ninja build with /MAP and compile_commands.json')
    parser.add_argument('--require-no-cpu', action='store_true',
                        help='fail milestone acceptance if the player still links the virtual CPU')
    parser.add_argument('--require-no-machine', action='store_true',
                        help='fail while the player links a virtual-machine object or any gsp_* symbol')
    parser.add_argument('--no-report', action='store_true',
                        help='skip the machine dependency report (player-linkage.tsv is still written)')
    args = parser.parse_args()
    reference, archive, reference_cpu, _ = link_map(args.build, 'wwf_engine')
    game, game_archive, player_cpu, uses_move_steps = link_map(args.build, 'wwf_game')
    if not reference or not archive or game or game_archive:
        parser.error('translated code must be present only in the reference player')
    refs = inventory(args.build, args.build / 'player-linkage.tsv')
    report = None
    if not args.no_report:
        report = machine_report(args.build, refs, args.build / 'machine-dependencies.tsv')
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
    if args.require_no_machine:
        cpu_objects, native_objects, model, api, _ = report
        problems = []
        if cpu_objects:
            problems.append('game still links the CPU core: ' + ', '.join(cpu_objects))
        if native_objects:
            problems.append('game still links the native layer: ' + ', '.join(native_objects))
        if model or api:
            names = sorted(set(model) | set(api))
            problems.append(f'game still links {len(names)} machine symbols: ' + ', '.join(names))
        if player_cpu:
            problems.append('game still links CPU functions: ' + ', '.join(sorted(player_cpu)))
        if problems:
            parser.error('. '.join(problems) + f'. Details: {args.build / "machine-dependencies.tsv"}')


if __name__ == '__main__':
    main()
