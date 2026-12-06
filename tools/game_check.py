"""The standalone game player against the reference: the same scenario, the same game state.

For each scenario it takes the natives_<scenario>_native command from ctest, runs it on
wwf_engine (the reference, with translated code) and on wwf_game (the standalone player), both with
--trace-game, and compares the frame-by-frame game hashes. This is the acceptance check for the
standalone player: it must reach the same game state without the machine behind it. Only the
scenarios that start through the port's own start are used at frame 0, the match scenarios from a
reference snapshot (--snapshot/--start-state): the arcade cold boot (--arcade-boot) still runs the
original boot code, which the standalone player does not carry yet.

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
# The scenarios and the frame they start from: the quick ones from the port's own start; the match
# ones from a reference snapshot, because the arcade cold boot is still original code.
# fight_2p_continue / fight_2p_timeout replay fight_2p's snapshot with the Free Play adjustment switched
# on before the match: the losing second player is offered the continue, Start takes it and the countdown
# running out ends it. They do not boot the cabinet (see CONTINUE), so the run starts with the free-play
# player entry that Start needs; the recorded board run would call the translated paid P_CONT instead.
SCENARIOS = [('quick_start', 0, None), ('quick_attract', 0, None), ('clock_out', 0, None),
             ('fight', 2400, None), ('random_select', 2400, None), ('fight_2p', 2400, None),
             ('fight_2p_continue', 2400, None), ('fight_2p_timeout', 2400, None)]
# The tests whose snapshot and first 2400 frames a scenario reuses (its ctest command).
BASE = {'fight_2p_continue': 'fight_2p', 'fight_2p_timeout': 'fight_2p'}
# The continue runs: free play instead of the cabinet boot, ADJFREPL set before the match (AUDIT 19), and
# the losing player's Start in the countdown for the first one.
CONTINUE = {'fight_2p_continue': ['--input', '6430,30,start2'], 'fight_2p_timeout': []}
# The continue screen's result: Start takes the continue (PSTATUS gets the second player's bit back) and
# the countdown running out drops it; the player must show the same first change as the reference.
OUTCOME = {'fight_2p_continue': [('PSTATUS', 6432, '0x00000003')],
           'fight_2p_timeout': [('PSTATUS', 6461, '0x00000001')]}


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
    command = [exe] + args + ['--cmos', str(cmos)]
    if trace:
        command += ['--trace', str(trace), '--trace-game']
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


def set_headless(args, frames):
    out = list(args)
    for index, arg in enumerate(out):
        if arg == '--headless' and index + 1 < len(out):
            out[index + 1] = str(frames)
            break
    return out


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
    config = {name: (from_frame, limit) for name, from_frame, limit in SCENARIOS}
    scenarios = args.scenarios or [name for name, _, _ in SCENARIOS]
    ok = True
    for scenario in scenarios:
        from_frame, limit = config.get(scenario, (0, None))
        base = BASE.get(scenario, scenario)
        try:
            command = test_command(os.path.abspath(args.build), base)
        except ValueError as error:
            print(error)
            return 2
        common = player_args(command)
        # The snapshot always comes from the base scenario's recorded command; a variant may only change
        # what happens after the state is loaded (Free Play's adjustment, an extra button).
        snapshot_common = common
        if scenario in CONTINUE:
            # Free Play: the recorded command boots the cabinet (paid), whose P_CONT is translated code.
            common = [a for a in common if a != '--arcade-boot'] + ['--adjust', '2401', '19', '1'] + CONTINUE[scenario]
        if limit:
            common = set_headless(common, limit)
        reference_trace = os.path.join(work, scenario + '_reference.trace')
        player_trace = os.path.join(work, scenario + '_player.trace')
        reference_cmos = os.path.join(work, scenario + '_reference.cmos')
        player_cmos = os.path.join(work, scenario + '_player.cmos')
        for path in (reference_trace, player_trace, reference_cmos, player_cmos):
            if os.path.exists(path):
                os.remove(path)
        starts = []
        if from_frame:
            state = os.path.join(work, base + f'_snap{from_frame}.state')
            if not os.path.exists(state):
                snapshot_args = set_headless(snapshot_common, from_frame + 1) + ['--snapshot', str(from_frame), state]
                result = run(args.reference, snapshot_args, None, reference_cmos + '.snap')
                if result.returncode != 0 or not os.path.exists(state):
                    print(f'{scenario}: snapshot failed ({result.returncode}): {result.stderr.strip()[-400:]}')
                    return 1
            starts = ['--start-state', str(from_frame), state]
        result = run(args.reference, common + starts, reference_trace, reference_cmos)
        if result.returncode != 0:
            print(f'{scenario}: reference failed ({result.returncode}): {result.stderr.strip()[-400:]}')
            return 1
        watch = ['--watch', 'PSTATUS'] if scenario in OUTCOME else []
        result = run(args.player, common + starts + watch, player_trace, player_cmos)
        if result.returncode != 0:
            print(f'{scenario}: player failed ({result.returncode}): {result.stderr.strip()[-400:]}')
            return 1
        for symbol, frame, value in OUTCOME.get(scenario, []):
            line = f'watch {symbol} frame {frame} = {value}'
            if line not in result.stdout:
                print(f'{scenario}: expected {line!r}')
                return 1
        label = f'{scenario} from {from_frame}' if from_frame else scenario
        if limit:
            label += f' to {limit}'
        ok = compare(reference_trace, player_trace, label) and ok
        if not ok:
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
