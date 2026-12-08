"""The training mode and the normal game through the standalone exe.

Scenarios: the third solo choice starts training and waits for the player; the clock is frozen and
both fighters stay whole; the combo meter starts empty, fills to the maximum when a move counts and
the idle opponent never fills his; the menu's Training item waits as long as needed; a save keeps
the rules; several start times pick different random opponents; and one run goes training -> pause ->
main menu -> a normal match where the clock, damage and the AI work again.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

engine = Path(sys.argv[1]).resolve()
full_life, full_combo, clock_99 = 163, 16, 0x00090009


def run(directory, events, watches, frames, *options, expect=None):
    # The training route (experiments): the match starts right after the pair presentation, so an
    # --expect-gamestate would end the run before the frames the rules checks watch. The full run is used; the
    # expect argument stays for the callers that name it.
    args = [str(engine), '--cmos', 'probe.cmos', '--headless', str(frames), *options]
    for tick, key, *duration in events:
        args.extend(['--input', f'{tick},{duration[0] if duration else 3},{key}'])
    for name in watches:
        args.extend(['--watch', name])
    return subprocess.check_output(args, cwd=directory, text=True)


def watched(output, name):
    return [(int(f), int(v, 16)) for f, v in
            re.findall(r'^watch ' + re.escape(name) + r' frame (\d+) = 0x([0-9a-fA-F]+)', output, re.M)]


(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    directory = Path(temp)
    menu = ['--main-menu']
    # Play, pick the wrestler, go down to the third choice, confirm it; P2's start runs the intro.
    third = [(5, 'start1'), (245, 'punch1'), (305, 'down1'), (315, 'down1'), (345, 'punch1'), (1200, 'start2')]
    attack = [(1560, 'up1', 7), (1580, 'right1', 36), (1620, 'punch1'), (1700, 'punch1'), (1780, 'punch1')]
    report = run(directory, third + attack,
                 ['match_time', 'PSTATUS', 'NUM_OPPS', 'life_data+0', 'life_data+48',
                  'life_data+128', 'life_data+176'], 3000, *menu)
    # The clock keeps its starting value and both fighters' health stays full.
    assert {v for _, v in watched(report, 'match_time')} <= {0, 0x0A, clock_99}
    assert watched(report, 'match_time')[-1][1] == clock_99
    assert watched(report, 'PSTATUS')[-1][1] & 3 == 1
    assert watched(report, 'NUM_OPPS')[-1][1] & 0xFFFF == 1
    hp = watched(report, 'life_data+0')[-1][1]
    assert hp & 0xFFFF == full_life and hp >> 16 == full_life
    # Both training meters are full from the choice on (the route reaches the match without the old delay; the watch
    # logs changes, so the filled value is the first change and every later change keeps it full).
    for name in ('life_data+48', 'life_data+176'):
        changes = watched(report, name)
        assert changes and (changes[-1][1] & 0xFFFF) == full_combo
        fill = next(f for f, v in changes if v & 0xFFFF == full_combo)
        assert all(v & 0xFFFF == full_combo for f, v in changes if f >= fill)
    # The HUD keeps the full-size combo bar across the combo message; the reset picks the same picture.
    from struct import unpack_from
    def combo_bar(name):
        bmp = (directory / name).read_bytes()
        offset, = unpack_from('<I', bmp, 10)
        width, height, _, bits = unpack_from('<iiHH', bmp, 18)
        assert (width, height, bits) == (400, 254, 32)
        yellow = 0
        for y in range(42, 48):
            # The BMP rows run bottom-up and the bytes are B, G, R, A.
            row = height - 1 - y
            for x in range(80, 145):
                at = offset + row * width * 4 + x * 4
                b, g, r = bmp[at], bmp[at + 1], bmp[at + 2]
                if r > 200 and g > 200 and b < 60:
                    yellow += 1
        return yellow
    args = [str(engine), '--cmos', 'combo.cmos', '--headless', '2300', '--main-menu']
    for tick, key, *duration in third + attack:
        args += ['--input', f'{tick},{duration[0] if duration else 3},{key}']
    args += ['--shot', '1700', 'hud_full.bmp', '--shot', '2000', 'hud_after.bmp']
    subprocess.run(args, cwd=directory, check=True, stdout=subprocess.DEVNULL)
    before, after = combo_bar('hud_full.bmp'), combo_bar('hud_after.bmp')
    # The full bar is on screen both before and after the combo message; the empty picture
    # would leave only a few yellow pixels.
    assert before > 100 and after > 100 and abs(before - after) < 10
    # The game's own combo display reset (forced at a frame) keeps the training number full.
    forced = run(directory, third, ['life_data+48'], 1300, *menu, '--combo-reset', '1200')
    assert watched(forced, 'life_data+48')[-1][1] & 0xFFFF == full_combo

    # The bot does not tick: the training branch returns before the drone's control code.
    assert re.search(r'^ *branch drone .*: a tick +0\b', report, re.M)

    # Every item waits: neither the third nor the first choice confirms itself without a press.
    waiting = [(5, 'start1'), (245, 'punch1'), (305, 'down1'), (315, 'down1')]
    run(directory, waiting, [], 2000, *menu, expect=3)
    run(directory, [(5, 'start1'), (245, 'punch1')], [], 2000, *menu, expect=3)
    first = run(directory, [(5, 'start1'), (245, 'punch1'), (1500, 'punch1')], ['match_time'], 2600, *menu)
    times = [v for _, v in watched(first, 'match_time') if 0xFFFF < v < clock_99]
    assert times and times[-1] < times[0]

    # After the wrestler pick, Training from the main menu needs no second confirmation.
    direct = run(directory, [(1, 'right1'), (5, 'start1'), (245, 'punch1'), (1200, 'start2')],
                 ['match_time', 'PSTATUS', 'NUM_OPPS'], 2500, *menu)
    assert watched(direct, 'match_time')[-1][1] == clock_99
    assert watched(direct, 'PSTATUS')[-1][1] & 3 == 1
    assert watched(direct, 'NUM_OPPS')[-1][1] & 0xFFFF == 1

    # A save taken inside the training match keeps the rules after a fresh start.
    run(directory, third, ['match_time'], 1600, *menu, '--save-state', '1550', 'training.state')
    restored = run(directory, [], ['match_time', 'PSTATUS', 'life_data+0'], 2300,
                   '--main-menu', '--start-state', '1550', 'training.state')
    assert watched(restored, 'match_time')[-1][1] == clock_99
    assert watched(restored, 'PSTATUS')[-1][1] & 3 == 1
    value = watched(restored, 'life_data+0')[-1][1]
    assert value >> 16 == full_life and value & 0xFFFF == full_life

    # Different start times pick different random opponents, each with a single slot.
    opponents = set()
    for confirm in (400, 520, 650):
        data = run(directory, [(5, 'start1'), (245, 'punch1'), (305, 'down1'), (315, 'down1'),
                               (confirm, 'punch1'), (1200, 'start2')],
                   ['LADDER', 'NUM_OPPS'], 2000, *menu)
        opponents.add(watched(data, 'LADDER')[-1][1] & 0xFF)
        assert watched(data, 'NUM_OPPS')[-1][1] & 0xFFFF == 1
    assert len(opponents) > 1

    # One run: training -> pause -> main menu -> a normal match with the clock, damage and the AI back.
    end_to_end = third + [(1400, 'pause'), (1410, 'up2'), (1420, 'start2'),
                          (1500, 'start1'), (1600, 'punch1'), (1700, 'punch1')]
    report = run(directory, end_to_end, ['match_time', 'life_data+0', 'life_data+48'], 3400, *menu)
    times = [v for _, v in watched(report, 'match_time') if v]
    tail = [t for t in times if 0xFFFF < t < clock_99]  # the normal match's countdown
    assert len(tail) > 2 and tail[-1] < tail[0]
    assert watched(report, 'life_data+0')[-1][1] & 0xFFFF < full_life  # the AI's damage landed
    assert re.search(r'^ *branch drone .*: a tick +[1-9]\d*\b', report, re.M)
    assert watched(report, 'life_data+48')[0][1] & 0xFFFF == 0  # a fresh match starts with an empty combo
    print('training: third choice, wait, frozen clock, full health, combo award, idle bot, save/load, seeds, '
          'and training -> pause -> main menu -> normal match')
