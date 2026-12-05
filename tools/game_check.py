"""The standalone game player against the reference: the same scenario, the same game state.

For each scenario it takes the natives_<scenario>_native command from ctest, runs it on
wwf_engine (the reference, with translated code) and on wwf_game (the standalone player), both with
--trace-game, and compares the frame-by-frame game hashes. This is the acceptance check for the
standalone player: it must reach the same game state without the machine behind it. Only the
scenarios that start through the port's own start are used: the arcade cold boot (--arcade-boot)
still runs the original boot code, which the standalone player does not carry yet.

    python tools/game_check.py --build build/engine --reference build/engine/wwf_engine.exe \
        --player build/engine/wwf_game.exe [--scenario NAME ...]

Exit 0 when every scenario matched, 1 on the first difference, 77 when the player is not built
(ctest treats it as skipped).
"""
import argparse
import os
import re
import shlex
import subprocess
import sys

CTEST = (r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions'
         r'\Microsoft\CMake\CMake\bin\ctest.exe')
OUTPUT_OPTIONS = {'--trace', '--cmos', '--report', '--blit-report'}
SCENARIOS = ['quick_start', 'quick_attract', 'clock_out']


def test_command(build, scenario):
    result = subprocess.run([CTEST, '-N', '-V', '-R', f'^natives_{scenario}_native$'], cwd=build,
                            capture_output=True, text=True, errors='replace')
    for line in result.stdout.splitlines():
        match = re.search(r'Test command: (.*wwf_engine\.exe.*)$', line)
        if match:
            return [a.strip('"') for a in shlex.split(match.group(1).strip(), posix=False)]
    raise ValueError(f'no wwf_engine command for scenario {scenario}')


def player_args(command):
    keep, i = [], 1  # drop the reference executable
    while i < len(command):
        arg = command[i]
        if arg == '--save-state':
            i += 3
            continue
        if arg in OUTPUT_OPTIONS:
            i += 2
            continue
        if arg == '--video-crosscheck':
            i += 1
            continue
        keep.append(arg)
        i += 1
    return keep


def run(exe, args, trace, cmos):
    command = [exe] + args + ['--trace', str(trace), '--trace-game', '--cmos', str(cmos)]
    result = subprocess.run(command, cwd=os.path.dirname(exe) or '.', capture_output=True, text=True,
                            errors='replace')
    return result


def compare(reference, player, scenario):
    with open(reference, encoding='utf8', errors='replace') as f:
        left = f.read().splitlines()
    with open(player, encoding='utf8', errors='replace') as f:
        right = f.read().splitlines()
    if len(left) != len(right):
        print(f'{scenario}: trace lengths differ ({len(left)} vs {len(right)})')
        return False
    for index, (a, b) in enumerate(zip(left, right)):
        if a != b:
            print(f'{scenario}: frame {index} differs\n  reference: {a[:160]}\n  player:    {b[:160]}')
            return False
    print(f'{scenario}: {len(left)} frames equal')
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', default='build/engine')
    parser.add_argument('--reference', default=os.path.join('build', 'engine', 'wwf_engine.exe'))
    parser.add_argument('--player', default=os.path.join('build', 'engine', 'wwf_game.exe'))
    parser.add_argument('--scenario', action='append', dest='scenarios')
    parser.add_argument('--work', default=os.path.join('build', 'game_check'))
    args = parser.parse_args()
    if not os.path.isfile(args.player):
        print(f'{args.player} is not built; skipping the player check')
        return 77
    work = os.path.abspath(args.work)
    os.makedirs(work, exist_ok=True)
    scenarios = args.scenarios or SCENARIOS
    ok = True
    for scenario in scenarios:
        try:
            command = test_command(os.path.abspath(args.build), scenario)
        except ValueError as error:
            print(error)
            return 2
        common = player_args(command)
        reference_trace = os.path.join(work, scenario + '_reference.trace')
        player_trace = os.path.join(work, scenario + '_player.trace')
        reference_cmos = os.path.join(work, scenario + '_reference.cmos')
        player_cmos = os.path.join(work, scenario + '_player.cmos')
        for path in (reference_trace, player_trace, reference_cmos, player_cmos):
            if os.path.exists(path):
                os.remove(path)
        result = run(args.reference, common, reference_trace, reference_cmos)
        if result.returncode != 0:
            print(f'{scenario}: reference failed ({result.returncode}): {result.stderr.strip()[-400:]}')
            return 1
        result = run(args.player, common, player_trace, player_cmos)
        if result.returncode != 0:
            print(f'{scenario}: player failed ({result.returncode}): {result.stderr.strip()[-400:]}')
            return 1
        ok = compare(reference_trace, player_trace, scenario) and ok
        if not ok:
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
