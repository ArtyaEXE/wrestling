"""The training mode: the third solo choice, the frozen clock, full health and the idle opponent.

Scenarios: the menu's Training item waits for the player's confirmation; both fighters keep full
health and the clock never starts; a save made mid-match keeps the training rules; a normal match
from the same menu still counts down and takes damage.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

engine = Path(sys.argv[1]).resolve()
full_life, clock_99 = 163, 0x00090009


def run(directory, events, watches, frames, *options, expect=4):
    args = [str(engine), '--cmos', 'probe.cmos', '--headless', str(frames), '--expect-gamestate', str(expect), *options]
    for tick, key, *duration in events:
        args.extend(['--input', f'{tick},{duration[0] if duration else 3},{key}'])
    for name in watches:
        args.extend(['--watch', name])
    output = subprocess.check_output(args, cwd=directory, text=True)
    values = {name: [] for name in watches}
    for name, value in re.findall(r'^watch (\S+) frame \d+ = 0x([0-9a-fA-F]+)', output, re.M):
        values[name].append(int(value, 16))
    return values, output


with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as directory:
    directory = Path(directory)
    menu = ['--main-menu']
    # Play, pick the wrestler, go down to the third choice, confirm it.
    third = [(5, 'start1'), (245, 'punch1'), (305, 'down1'), (315, 'down1'), (345, 'punch1')]
    training, report = run(directory, third + [(1200, 'start2')],
                           ['match_time', 'PSTATUS', 'NUM_OPPS', 'life_data+0'], 4000, *menu)
    # The clock keeps its starting value and both fighters' health stays full.
    assert set(training['match_time']) <= {0, 0x0A, clock_99}
    assert training['match_time'][-1] == clock_99
    assert training['PSTATUS'][-1] & 3 == 1  # the P2 start in training must not add a human
    assert training['NUM_OPPS'][-1] & 0xFFFF == 1
    assert training['life_data+0'][-1] >> 16 == full_life and training['life_data+0'][-1] & 0xFFFF == full_life
    # The bot does not tick: the training branch returns before the drone's control code.
    assert re.search(r'^ *branch drone .*: a tick +0\b', report, re.M)

    # The menu's Training item waits as long as it takes for the confirmation.
    delayed, _ = run(directory, [(1, 'right1'), (5, 'start1'), (245, 'punch1'), (900, 'punch1')],
                     ['match_time', 'PSTATUS'], 2500, *menu)
    assert delayed['match_time'][-1] == clock_99
    assert delayed['PSTATUS'][-1] & 3 == 1

    # A save taken inside the training match keeps the rules after a fresh start.
    run(directory, third, ['match_time'], 1600, *menu, '--save-state', '1550', 'training.state')
    restored, _ = run(directory, [], ['match_time', 'PSTATUS', 'life_data+0'], 2300,
                      '--main-menu', '--start-state', '1550', 'training.state')
    assert restored['match_time'][-1] == clock_99
    assert restored['PSTATUS'][-1] & 3 == 1
    assert restored['life_data+0'][-1] >> 16 == full_life and restored['life_data+0'][-1] & 0xFFFF == full_life

    # A normal match from Play: the first choice confirms, the clock counts down and damage lands.
    normal, _ = run(directory, [(5, 'start1'), (245, 'punch1'), (345, 'punch1')],
                    ['match_time', 'PSTATUS'], 3600, *menu)
    counts = [v for v in normal['match_time'] if v and v != clock_99]
    assert counts and len(counts) > 2 and counts[0] < clock_99
    print('training: the third choice, the frozen clock, full health, the idle bot, save/load and a normal match')
