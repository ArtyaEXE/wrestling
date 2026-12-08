"""Drive the three solo choices and observe both wrestlers' live game data."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

engine = Path(sys.argv[1]).resolve()
full_life, full_combo, clock_99 = 163, 16, 0x00090009


def run(directory, events, watches, frames, *options):
    args = [str(engine), '--cmos', '', '--headless', str(frames), '--expect-gamestate', '4', *options]
    for tick, key, *duration in events:
        args.extend(['--input', f'{tick},{duration[0] if duration else 3},{key}'])
    for name in watches:
        args.extend(['--watch', name])
    output = subprocess.check_output(args, cwd=directory, text=True)
    values = {name: [] for name in watches}
    for name, value in re.findall(r'^watch (\S+) frame \d+ = 0x([0-9a-fA-F]+)', output, re.M):
        values[name].append(int(value, 16))
    assert all(values.values())
    return values, output


def training(player, confirm):
    return [(5, f'start{player}'), (245, f'punch{player}'), (305, f'down{player}'),
            (315, f'down{player}'), (confirm, f'punch{player}'), (1200, f'start{3-player}')]


def check_meters(values, slot):
    # life_data contains four 16-bit words per wrestler. Slot 2 is the first CPU.
    hp = f'life_data+{slot * 64}'
    combo = f'life_data+{slot * 64 + 48}'
    assert {v & 0xffff for v in values[hp]} == {0, full_life}
    assert {v & 0xffff for v in values[combo]} == {0, full_combo}


with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as directory:
    opponents = []
    for player, confirm, frames in [(1, 345, 8500), (2, 377, 1800)]:
        keys = ['PSTATUS', 'NUM_OPPS', 'LADDER', 'match_time', 'COMBO_FLASH_FLAG', 'process_ptrs', 'process_ptrs+64']
        for slot in [player - 1, 2]:
            keys += [f'life_data+{slot*64}', f'life_data+{slot*64 + 48}']
        # Start from the front menu for P1 and the arcade Start 2 switch for solo P2.
        options = ['--main-menu', '--save-state', '1550', 'training.state'] if player == 1 else []
        data, report = run(directory, training(player, confirm), keys, frames, *options)
        assert set(data['match_time']) == {0, clock_99}
        assert data['PSTATUS'][-1] & 3 == 1 << (player - 1)
        assert data['NUM_OPPS'][-1] & 0xffff == 1
        opponents.append(data['LADDER'][-1] & 255)
        assert data['COMBO_FLASH_FLAG'][-1] == 0x00010001
        check_meters(data, player - 1)
        check_meters(data, 2)
        assert re.search(r'^native adjust_health +ran +0,', report, re.M)
        assert re.search(r'^ *branch drone \(C\+\+\): a tick +0\b', report, re.M)
        if player == 1:
            human = data['process_ptrs'][-1]
            dummy = data['process_ptrs+64'][-1]
            assert human and dummy and human != dummy
    assert opponents[0] != opponents[1]

    restore = ['--main-menu', '--start-state', '1550', 'training.state']
    # PLYR.EQU offsets of OBJ_XPOSINT, OBJ_ZPOSINT, DRN_BUT and DRN_JOY, in bits.
    x, z, buttons, stick = [hex(dummy + offset) for offset in (0x110, 0x150, 0x960, 0x990)]
    resumed, _ = run(directory, [], ['match_time', 'life_data+48', 'life_data+176', x, z, buttons, stick],
                     2300, *restore)
    assert resumed['match_time'] == [clock_99]
    for name in ['life_data+48', 'life_data+176']:
        assert all(v & 0xffff == full_combo for v in resumed[name])
    assert all(len(resumed[coord]) == 1 for coord in (x, z))
    assert resumed[buttons] == resumed[stick] == [0]

    # Close the gap and punch. WHOHITME on the dummy must point to the human.
    hitter = hex(dummy + 0x4e0)
    attack = [(1560, 'up1', 7), (1580, 'right1', 36), (1620, 'punch1')]
    struck, report = run(directory, attack, [hitter, buttons, stick, 'life_data+128'], 1950, *restore)
    assert human in struck[hitter] and struck[buttons] == struck[stick] == [0]
    assert all(v & 0xffff == full_life for v in struck['life_data+128'])
    # the hit went through adjust_health's training branch (called from native code: the probe, not the entry)
    assert re.search(r'^ +branch adjust_health: training keeps full life +[1-9]', report, re.M)

    for row in [0, 1]:
        events = [(5, 'start1'), (245, 'punch1')] + ([(1260, 'down1')] if row else []) + [(1300, 'punch1')]
        normal, report = run(directory, events, ['NUM_OPPS', 'match_time', 'belt_type'], 2450, '--main-menu')
        assert normal['NUM_OPPS'][-1] & 0xffff == row + 1
        assert normal['belt_type'][-1] & 0xffff == row
        assert normal['match_time'][-1] not in (0, clock_99)
        assert re.search(r'^ *branch drone \(C\+\+\): a tick +[1-9]', report, re.M)
        clock_start = re.search(r'^watch match_time frame (\d+) = 0x00090009', report, re.M)
        assert clock_start and int(clock_start[1]) > 1300

    two_players = [(5, 'start1'), (90, 'start2'), (245, 'punch1+punch2'),
                   (1260, 'down1+down2'), (1300, 'punch1+punch2')]
    coop, report = run(directory, two_players, ['royal_rumble', 'match_time'], 1900, '--main-menu')
    assert coop['royal_rumble'][-1] & 0xffff == 1
    clock_start = re.search(r'^watch match_time frame (\d+) = 0x00090009', report, re.M)
    assert clock_start and int(clock_start[1]) > 1300
