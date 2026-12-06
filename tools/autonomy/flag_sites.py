"""Group the linked player's virtual CPU flag sites by writer, reader and call chain.

The libclang audit records every ``c->n/z/c/v`` access as a ``cpu-state`` site. This tool marks each position
as a write or a read from its source line, collapses the audit's per-instantiation records to distinct source
positions, and sorts them into three buckets: the standalone game (the wwf_game object list), the FWM3 save
format (``state_io.cpp`` and the save/load/hash helpers of ``player.cpp``) and the machine layer (the virtual
CPU headers and objects that only the reference links, e.g. ``cpu/gsp.h``).

In the game bucket it answers the planning question: for every flag, who writes it and who decides by it.
A function is *internal* when it writes the flag itself or calls one of the known setters
(``gsp_add``/``gsp_sub``/``gsp_addxy``/``gsp_subxy``/the shifts/``set_result_flags``/``GSP_NZ``); *callee*
when a call inside it (up to ``--depth``) reaches a writer - these are possible suppliers, the graph does not
prove which write a specific read sees; *generated* when it runs a generated move program (``run_move``), the
answer comes from ``build/xlat/moves.inc``; *outside* otherwise (a caller, a callback).

python tools/autonomy/flag_sites.py build/engine [--tsv build/flag-sites.tsv] [--flag c] [--depth 3] [--all]
"""
import argparse
import re
from collections import Counter, defaultdict
from pathlib import Path

from batch import linked_sources, read_sites
from build_env import environment, ROOT

FLAGS = ('n', 'z', 'c', 'v')
# Calls that write the flags from the library side; the audit only sees their names, not the member write.
# A function's own reads become internal when one of these is called in it (gsp_xy_flags writes n/v from the
# low half and z/c from the high half, so the xy helpers set all four).
SETTERS = {'gsp_add': 'nzcv', 'gsp_sub': 'nzcv', 'gsp_addxy': 'nzcv', 'gsp_subxy': 'nzcv',
           'gsp_sll': 'cz', 'gsp_srl': 'cz', 'gsp_rl': 'cz', 'gsp_sla': 'nzcv', 'gsp_sra': 'nzc',
           'set_result_flags': 'nzv', 'GSP_NZ': 'nz'}
FORMAT_FILES = {'engine/src/game/state_io.cpp'}
FORMAT_OWNERS = {'state_hash', 'save_state', 'load_state'}
GENERATED = {'run_move', 'call_local_move', 'call_move_routine'}
GENERATED_OWNERS = ('call_local_move', 'call_move_routine')
# The flag plumbing itself: these evaluate or publish the flags on purpose.
EVALUATORS = {'cond', 'le', 'status', 'set_status'}


def read_lines(path):
    return (ROOT / path).read_text(encoding='utf8', errors='replace').splitlines()


def direction(text, column, flag):
    """Write when the member at the reported column is an assignment target (GSP_NZ writes n and z)."""
    position = column - 1
    if text[position:position + len(flag)] == flag:
        rest = text[position + len(flag):].lstrip()
        if rest.startswith('=') and not rest.startswith('=='):
            return 'write'
        return 'write' if any(rest.startswith(op) for op in ('|=', '&=', '^=', '+=', '-=', '++', '--')) else 'read'
    return 'write' if re.search(r'\bGSP_NZ\s*\(', text) else 'read'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--tsv', type=Path, help='write one row per distinct source position')
    parser.add_argument('--flag', choices=FLAGS, help='only this flag')
    parser.add_argument('--depth', type=int, default=3, help='how deep the callee search goes (default 3)')
    parser.add_argument('--all', action='store_true', help='include machine/ and other engine sources')
    args = parser.parse_args()

    env = environment()
    build = args.build.resolve()
    rows = linked_sources(build, env, set())
    sites = read_sites(build, env, rows, set())
    prefix = 'engine/src/' if args.all else 'engine/src/game/'

    lines, positions = {}, {}
    records = 0
    linked = {Path(row['file']).relative_to(ROOT).as_posix() for row in rows}
    for site in sites:
        if site.kind != 'cpu-state' or site.name not in FLAGS or not site.path.startswith(prefix):
            continue
        records += 1
        key = (site.path, site.line, site.column, site.name)
        if site.path not in lines:
            lines[site.path] = read_lines(site.path)
        positions[key] = (site.owner, direction(lines[site.path][site.line - 1], site.column, site.name))

    def bucket_of(path, line, owner):
        # The build target decides: a linked object is the player's, including the machine/player_*.cpp files
        # that wwf_game still compiles; a machine/ unit or header that is not in wwf_game is the virtual CPU
        # layer. The FWM3 format is carved out of the player's own objects.
        if path in FORMAT_FILES or (path.endswith('player.cpp') and owner in FORMAT_OWNERS):
            return 'format'
        if path in linked:
            return 'game'
        if path.startswith('engine/src/machine/'):
            return 'machine'
        return 'game'

    # The call graph: who calls whom, plus the setters each function invokes.
    callees = defaultdict(set)
    setters = defaultdict(set)
    for site in sites:
        if site.kind == 'call' and site.name:
            callees[site.owner].add(site.name)
            if site.name in SETTERS:
                setters[site.owner].update(SETTERS[site.name])

    writers, readers = defaultdict(set), defaultdict(set)
    buckets = Counter()
    table = []
    for (path, line, column, flag), (owner, direct) in sorted(positions.items()):
        bucket = bucket_of(path, line, owner)
        buckets[bucket] += 1
        table.append((path, line, column, owner, flag, direct, bucket))
        if bucket == 'game':
            (writers if direct == 'write' else readers)[owner].add(flag)
    # A function also writes the flags of the setters it calls (the member write is in the library).
    for owner, flags in setters.items():
        writers[owner].update(flags)

    def writes(flag, name, depth, seen):
        if depth < 0 or name in seen:
            return ''
        seen.add(name)
        if flag in writers.get(name, ()):
            return name
        for callee in callees.get(name, ()):
            found = writes(flag, callee, depth - 1, seen)
            if found:
                return found
        return ''

    chains = defaultdict(Counter)
    outside = []
    for owner, flags in sorted(readers.items()):
        for flag in sorted(flags):
            if owner in EVALUATORS:
                chains[flag]['evaluator'] += 1
                continue
            if owner.startswith(GENERATED_OWNERS):
                chains[flag]['generated'] += 1
                continue
            if flag in writers.get(owner, ()):
                chains[flag]['internal'] += 1
                continue
            found = ''
            for callee in callees.get(owner, ()):
                found = writes(flag, callee, args.depth - 1, set())
                if found:
                    break
            if found:
                chains[flag]['callee'] += 1
            else:
                chains[flag]['outside'] += 1
                outside.append((flag, owner, sorted(callees.get(owner, ()))))

    print(f'{len(positions)} distinct flag positions ({records} audit records): '
          f'game {buckets["game"]}, machine {buckets["machine"]}, format {buckets["format"]}')
    print()
    for flag in FLAGS:
        if args.flag and flag != args.flag:
            continue
        game = [row for row in table if row[4] == flag and row[6] == 'game']
        writes_count = sum(1 for row in game if row[5] == 'write')
        chain = chains[flag]
        print(f'{flag}: {writes_count} writes, {len(game) - writes_count} reads; readers internal {chain["internal"]}, '
              f'callee {chain["callee"]}, evaluator {chain["evaluator"]}, generated {chain["generated"]}, '
              f'outside {chain["outside"]}')

    print()
    print(f'{"file":<44} {"write":>5} {"read":>4} {"mach":>4} {"fmt":>4}')
    by_file = defaultdict(Counter)
    for path, line, column, owner, flag, direct, bucket in table:
        key = {'game': 'write' if direct == 'write' else 'read', 'machine': 'mach', 'format': 'fmt'}[bucket]
        by_file[path][key] += 1
    for path, counts in sorted(by_file.items(), key=lambda item: (-(item[1]['write'] + item[1]['read']), item[0])):
        print(f'{path:<44} {counts["write"]:>5} {counts["read"]:>4} {counts["mach"]:>4} {counts["fmt"]:>4}')

    print()
    print('readers whose writer is not inside the same function (possible suppliers, not a proof):')
    for flag, owner, calls in outside:
        print(f'  {flag} in {owner}: outside (calls: {", ".join(calls[:4]) or "-"})')

    if args.tsv:
        with open(args.tsv, 'w', encoding='utf8', newline='') as f:
            f.write('file\tline\tcolumn\towner\tflag\tdirection\tbucket\n')
            for path, line, column, owner, flag, direct, bucket in table:
                f.write(f'{path}\t{line}\t{column}\t{owner}\t{flag}\t{direct}\t{bucket}\n')
        print(f'\nwrote {args.tsv}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
