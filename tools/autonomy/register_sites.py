"""Report the standalone target's links to the virtual CPU's PC and SP from the existing libclang audit sites.

Reuses tools/autonomy/batch.py (semantic_parser -> ast.cpp): ast.cpp already emits ``cpu-state`` for ``gsp.pc`` and
``stack-register`` for a constant-index ``gsp.r[15]`` (SP) access, so the baseline is the same typed source data
the audit uses for its other dependency families.

python tools/autonomy/register_sites.py build/engine [--tsv build/virtual-registers.tsv]
"""
import argparse
import json
from collections import Counter, defaultdict
from pathlib import Path

from batch import linked_sources, read_sites
from build_env import environment


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--tsv', type=Path, help='write one row per site')
    parser.add_argument('--all', action='store_true', help='include machine/ and other engine sources, not only the game')
    args = parser.parse_args()

    env = environment()
    build = args.build.resolve()
    rows = linked_sources(build, env, set())
    sites = read_sites(build, env, rows, set())

    prefix = 'engine/src/' if args.all else 'engine/src/game/'
    pc = [s for s in sites if s.kind == 'cpu-state' and s.name == 'pc' and s.path.startswith(prefix)]
    sp = [s for s in sites if s.kind == 'stack-register' and s.path.startswith(prefix)]
    other = [s for s in sites if s.kind == 'cpu-state' and s.name != 'pc' and s.path.startswith(prefix)]
    registers = [s for s in sites if s.kind == 'register-index' and s.path.startswith(prefix)]

    by_file = defaultdict(lambda: Counter())
    for site in pc:
        by_file[site.path]['pc'] += 1
    for site in sp:
        by_file[site.path]['sp'] += 1
    for site in other:
        by_file[site.path]['other_cpu'] += 1
    for site in registers:
        by_file[site.path]['indexed_register'] += 1

    # The audit records one site per instantiation, so a template/header used by many units appears many
    # times at one source position; report both the records and the distinct positions they stand for.
    pc_positions = {(s.path, s.line, s.column) for s in pc}
    sp_positions = {(s.path, s.line, s.column) for s in sp}
    print(f'PC accesses: {len(pc)} records in {len({s.path for s in pc})} files, {len({s.owner for s in pc})} '
          f'functions ({len(pc_positions)} source positions)')
    print(f'SP accesses: {len(sp)} records in {len({s.path for s in sp})} files, {len({s.owner for s in sp})} '
          f'functions ({len(sp_positions)} source positions)')
    print(f'other virtual CPU state: {len(other)}, non-SP indexed registers: {len(registers)}')
    print()
    print(f'{"file":<48} {"pc":>4} {"sp":>4} {"other":>5} {"reg":>4}')
    for path, counts in sorted(by_file.items(), key=lambda item: (-(item[1]["pc"] + item[1]["sp"]), item[0])):
        print(f'{path:<48} {counts["pc"]:>4} {counts["sp"]:>4} {counts["other_cpu"]:>5} {counts["indexed_register"]:>4}')

    if args.tsv:
        with open(args.tsv, 'w', encoding='utf8', newline='') as f:
            f.write('file\tline\tcolumn\towner\tkind\tname\n')
            for site in sorted(pc + sp + other + registers, key=lambda s: (s.path, s.line, s.column, s.kind)):
                f.write(f'{site.path}\t{site.line}\t{site.column}\t{site.owner}\t{site.kind}\t{site.name}\n')
        print(f'\nwrote {args.tsv}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
