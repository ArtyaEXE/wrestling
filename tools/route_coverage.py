"""Line coverage of the game sources by the acceptance routes, for either player build.

Builds nothing: it replays the recorded scenario commands of an instrumented build and reports how
much of engine/src is executed. The instrumented build needs clang-cl, because llvm-cov reads the
profile format it writes:

    cmake -S engine -B build/cov -G Ninja -DCMAKE_BUILD_TYPE=Debug \
          -DCMAKE_C_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" \
          -DCMAKE_CXX_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" \
          -DSDL2_DIR=third_party/SDL2-2.30.9/cmake -DWWF_HEADLESS_TESTS=ON \
          -DCMAKE_C_FLAGS="-D__PRFCHWINTRIN_H /EHsc /GR -fno-inline -fprofile-instr-generate -fcoverage-mapping" \
          -DCMAKE_CXX_FLAGS="-D__PRFCHWINTRIN_H /EHsc /GR -fno-inline -fprofile-instr-generate -fcoverage-mapping"
    cmake --build build/cov --target wwf_engine wwf_game
    python tools/route_coverage.py build/cov --player game

Debug without inlining is deliberate: at -O2 the small helpers are inlined into their callers and
the report credits the wrong file. `--player engine` measures the hybrid reference build, `game` the
standalone player (the milestone's target). The SDL header conflict (_m_prefetch redefined on clang)
is why the flags carry -D__PRFCHWINTRIN_H, and /EHsc because the generated tables throw.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys

LLVM = Path(r'C:\Program Files\LLVM\bin')
CTEST = Path(r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7'
             r'\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe')
# The commands write these; a coverage run only needs the frames played.
OUTPUT_OPTIONS = {'--trace', '--report', '--cmos', '--blit-report'}
OUTPUT_FLAGS = {'--video-crosscheck'}


def test_commands(build, pattern):
    """Scenario name -> argv for the tests whose name matches `pattern`, from the build's own list."""
    listing = subprocess.run([CTEST, '-N', '-V'], cwd=build, capture_output=True, text=True, errors='replace')
    commands, names = {}, {}
    for line in listing.stdout.splitlines():
        m = re.match(r'\s*(\d+): Test command: (.*)$', line)
        if m:
            commands[m.group(1)] = [a.strip('"') for a in re.findall(r'"[^"]*"|\S+', m.group(2))]
        m = re.match(r'\s*Test\s+#(\d+): (\S+)$', line)
        if m:
            names[m.group(1)] = m.group(2)
    runs = {}
    for number, name in names.items():
        if re.search(pattern, name) and number in commands:
            runs[name] = commands[number]
    return runs


def scenario_argv(argv, player, free_play):
    """The same route with the chosen player and without the outputs it used to write.

    The standalone player has no translated board startup, so the recorded routes that boot the
    cabinet (--arcade-boot) are replayed through its own free play instead.
    """
    args, i = [], 1
    while i < len(argv):
        if free_play and argv[i] == '--arcade-boot':
            i += 1
            continue
        # The recorded routes insert coins for the cabinet; the standalone player runs free play and
        # its coin edge would reach the translated cabinet routine it does not have.
        if free_play and argv[i] == '--input' and i + 1 < len(argv) and 'coin' in argv[i + 1]:
            i += 2
            continue
        if argv[i] in OUTPUT_OPTIONS:
            i += 2
            continue
        if argv[i] in OUTPUT_FLAGS:
            i += 1
            continue
        args.append(argv[i])
        i += 1
    return [str(player)] + args


def run(argv, build, profile):
    env = {**os.environ, 'LLVM_PROFILE_FILE': str(profile)}
    result = subprocess.run(argv, cwd=build, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    return profile.name, result.returncode, result.stderr.decode(errors='replace')[-500:]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('build', type=Path, help='instrumented build directory (clang-cl, coverage flags)')
    parser.add_argument('--player', choices=('engine', 'game'), default='engine',
                        help='engine: the hybrid reference build; game: the standalone player')
    parser.add_argument('--jobs', type=int, default=8)
    parser.add_argument('--tests', default=r'^natives_.*_native$', help='regex for the tests to replay')
    parser.add_argument('--out', type=Path, help='report directory (default: BUILD/coverage)')
    parser.add_argument('--keep', action='store_true', help='keep the raw profiles')
    parser.add_argument('--reuse', action='store_true', help='merge the profiles already collected')
    parser.add_argument('--allow-failures', action='store_true', help='report the routes that fault instead of stopping')
    args = parser.parse_args()
    build = args.build.resolve()
    player = build / ('wwf_engine.exe' if args.player == 'engine' else 'wwf_game.exe')
    if not player.exists():
        sys.exit(f'{player}: build the {args.player} target first')
    out = (args.out or build / 'coverage').resolve()
    raw = out / 'raw'
    profiles = list(raw.glob('*.profraw')) if raw.is_dir() else []
    if not (args.reuse and profiles):
        if out.exists():
            shutil.rmtree(out)
        raw.mkdir(parents=True)
        (build / 'test_tmp').mkdir(exist_ok=True)
        runs = test_commands(build, args.tests)
        if not runs:
            sys.exit('no matching tests in this build')
        print(f'{len(runs)} routes on {player.name}')
        failed = []
        def command(name, argv):
            # A route must start from the settings it was recorded with, not from whatever the previous
            # route left in the shared default cmos file: give each its own, like the ctest scenarios.
            cmos = build / 'test_tmp' / f'cov_{name}.cmos'
            cmos.unlink(missing_ok=True)
            return scenario_argv(argv, player, args.player == "game") + ['--cmos', str(cmos)]

        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = [pool.submit(run, command(name, argv), build, raw / f'{name}.profraw')
                       for name, argv in sorted(runs.items())]
            for future in futures:
                name, code, err = future.result()
                if code != 0:
                    failed.append((name, code, err))
        profiles = list(raw.glob('*.profraw'))
        if failed:
            for name, code, err in failed[:5]:
                print(f'{name}: exit {code}\n{err}')
            if not args.allow_failures:
                sys.exit(f'{len(failed)} of {len(runs)} routes failed')
            print(f'{len(failed)} of {len(runs)} routes faulted; the rest is measured: '
                  + ', '.join(name for name, _code, _err in failed))
    print(f'{len(profiles)} profiles')
    merged = out / 'coverage.profdata'
    subprocess.run([LLVM / 'llvm-profdata.exe', 'merge', '-sparse', *map(str, profiles), '-o', str(merged)],
                   check=True)
    report = subprocess.run([LLVM / 'llvm-cov.exe', 'export', str(player),
                             f'-instr-profile={merged}', '-format=text', '-summary-only'],
                            capture_output=True, check=True)
    (out / 'coverage.json').write_bytes(report.stdout)
    data = json.loads(report.stdout.decode('utf8'))
    files = []
    for entry in data['data']:
        for row in entry.get('files', []):
            name = row['filename'].replace('\\', '/')
            if '/engine/src/' not in name:
                continue
            summary = row['summary']
            files.append([name.split('/engine/src/')[-1], summary['lines']['count'],
                          summary['lines']['covered'], round(summary['lines']['percent'], 1),
                          summary['functions']['count'], summary['functions']['covered']])
    files.sort(key=lambda row: -(row[1] - row[2]))
    with (out / 'coverage.tsv').open('w', encoding='utf8', newline='') as f:
        f.write('source\tlines\tcovered\tpercent\tfunctions\tcovered_functions\n')
        for row in files:
            f.write('\t'.join(str(value) for value in row) + '\n')
    game = [row for row in files if row[0].startswith('game/')]
    lines = sum(row[1] for row in game)
    covered = sum(row[2] for row in game)
    functions = sum(row[4] for row in game)
    covered_functions = sum(row[5] for row in game)
    print(f'engine/src/game: {covered} of {lines} lines ({100.0 * covered / max(lines, 1):.1f}%), '
          f'{covered_functions} of {functions} functions, {len(game)} files')
    print(f'engine/src total: {len(files)} files, report: {out / "coverage.tsv"}')
    print('least covered game files:')
    for name, count, hit, percent, _functions, _hit in game[:12]:
        print(f'  {name:<44} {percent:5.1f}%  {count - hit:>5} of {count} lines missed')
    if not args.keep:
        shutil.rmtree(raw)


if __name__ == '__main__':
    main()
