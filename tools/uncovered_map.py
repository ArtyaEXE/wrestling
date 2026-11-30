"""The game code the scenarios never reach: blocks of the original's game routines (class `game`, as
gameplay_inventory classifies them) that no run of the original (--no-natives, the 41 CTest scenarios) executes.
Their C++ has no trace to be checked against; before the machine goes (PLAN-6.3 stage 1) each routine gets a
scenario, a bench, or is marked dead code.

    python tools/uncovered_map.py [-j N] [--summarize-only]

Writes build/uncovered/<scenario>.blocks (the original's visited blocks), build/uncovered/uncovered.tsv (one row a
routine: module, routine, blocks never run, blocks of the routine, first address) and prints a summary per module.
"""
import argparse
import collections
import concurrent.futures
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fastcheck  # noqa: E402
from gameplay_inventory import block_class  # noqa: E402
from phase_profile import ROOT, routine_index  # noqa: E402

BUILD = ROOT / 'build' / 'engine'
OUT = ROOT / 'build' / 'uncovered'


def collect(jobs):
    commands = fastcheck.ctest_commands()
    OUT.mkdir(parents=True, exist_ok=True)

    def run(item):
        name, cmd = item
        argv = [a for a in cmd['original'] if a not in ('--trace-game', '--video-crosscheck')]
        path = OUT / (name + '.blocks')
        path.unlink(missing_ok=True)
        cmos = OUT / (name + '.cmos')  # each run its own CMOS (the default file is shared)
        cmos.unlink(missing_ok=True)
        with (OUT / (name + '.log')).open('w') as log:
            subprocess.run(argv + ['--cmos', str(cmos), '--original-blocks', str(path)], cwd=BUILD, stdout=log,
                           stderr=subprocess.STDOUT, check=True)
        print(f'{name} profiled', flush=True)

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(run, commands.items()))
    return sorted(commands)


def summarize(names):
    visited = set()
    for name in names:
        for line in (OUT / (name + '.blocks')).read_text().splitlines():
            visited.add(int(line.split()[0], 16))
    owners = routine_index(BUILD / 'xlat', ('DIDNT_MAKE_IT', 'FIND_HIGH_TABLE_LEVEL'))
    routines = collections.defaultdict(lambda: [0, 0, None])  # (module, routine) -> never run, blocks, first
    for address, (module, routine, _) in sorted(owners.items()):
        if block_class(module, routine) != 'game':
            continue
        row = routines[(module, routine)]
        row[1] += 1
        if address not in visited:
            row[0] += 1
            if row[2] is None:
                row[2] = address
    modules = collections.defaultdict(lambda: [0, 0, 0, 0])  # never-run blocks, blocks, untouched routines, partial
    with (OUT / 'uncovered.tsv').open('w', encoding='utf-8', newline='\n') as report:
        print('module\troutine\tnever_run\tblocks\tfirst_never_run', file=report)
        for (module, routine), (never, blocks, first) in sorted(routines.items()):
            m = modules[module]
            m[0] += never
            m[1] += blocks
            if never == blocks:
                m[2] += 1
            elif never:
                m[3] += 1
            if never:
                print(module, routine, never, blocks, f'{first:08X}', sep='\t', file=report)
    print('module\tnever_run\tblocks\troutines_never_run\troutines_partly_run')
    total = [0, 0, 0, 0]
    for module, row in sorted(modules.items(), key=lambda kv: -kv[1][0]):
        if row[0]:
            print(module, *row, sep='\t')
        total = [a + b for a, b in zip(total, row)]
    print('TOTAL', *total, sep='\t')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-j', type=int, default=6)
    parser.add_argument('--summarize-only', action='store_true')
    args = parser.parse_args()
    names = sorted(fastcheck.ctest_commands()) if args.summarize_only else collect(args.j)
    summarize(names)


if __name__ == '__main__':
    main()
