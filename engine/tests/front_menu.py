"""Drive the playable front menu with the same controls used by the window."""
import subprocess
import sys
import tempfile
from pathlib import Path
from struct import unpack_from


engine = Path(sys.argv[1]).resolve()
# The player (wwf_game) has no translated-code-only mode: its own baseline runs the reference build,
# which is built beside it. A plain reference engine is used for both sides as before.
reference = engine.with_name('wwf_engine.exe') if engine.name.startswith('wwf_game') else engine
(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    directory = Path(temp)

    def session(frames, state, inputs, shots=()):
        args = [str(engine), '--main-menu', '--no-sound', '--cmos', 'player.cmos',
                '--headless', str(frames), '--expect-gamestate', str(state)]
        for frame, action in inputs:
            args.extend(['--input', f'{frame},2,{action}'])
        for frame, name in shots:
            args.extend(['--shot', str(frame), name])
        subprocess.run(args, cwd=directory, stdout=subprocess.DEVNULL, check=True)

    def picture(name):
        return (directory / name).read_bytes()

    settings = [(1, 'down1'), (5, 'start1')]  # Play/Training on top, Settings below
    session(2401, 1, [(50, 'test')], [(0, 'home.bmp'), (8, 'glow.bmp'), (2400, 'idle.bmp')])
    assert picture('home.bmp') == picture('idle.bmp')
    assert picture('home.bmp') != picture('glow.bmp')

    # At each step the moving edges are slices of the closed frame. The opening
    # reveals the destination underneath; double input cannot change that page.
    session(54, 1, settings + [(9, 'punch1'), (19, 'right2'), (32, 'block1'), (38, 'start1')],
            [(i, f'door-{i}.bmp') for i in list(range(5, 26)) + list(range(32, 53))])
    def rows(frame):
        bmp = picture(f'door-{frame}.bmp')
        offset, = unpack_from('<I', bmp, 10)
        return [bmp[i:i+1600] for i in range(offset, len(bmp), 1600)]

    stone = rows(15)
    assert stone == rows(42)
    assert rows(5) != rows(25) and rows(32) != rows(52)
    for start in (5, 32):
        for t in range(1, 20):
            width = min(t, 20-t) * 20 * 4
            backdrop = rows(start if t < 10 else start+20)
            for actual, panel, base in zip(rows(start+t), stone, backdrop):
                assert actual == panel[800-width:800] + base[width:1600-width] + panel[800:800+width]

    # Keep confirm down across the reveal. Only a fresh press may enter Gameplay.
    args = [str(engine), '--main-menu', '--no-sound', '--headless', '55',
            '--input', '1,2,down1', '--input', '5,26,start1', '--input', '33,2,start1',
            '--shot', '28', 'held.bmp', '--shot', '54', 'fresh.bmp', '--cmos', 'player.cmos']
    subprocess.run(args, cwd=directory, check=True, stdout=subprocess.DEVNULL)
    session(29, 1, settings, [(28, 'released.bmp')])
    assert picture('held.bmp') == picture('released.bmp')

    # The top row's glow must leave the Settings heading and its margin clear in every phase.
    def heading(name):
        bmp = picture(name)
        offset, = unpack_from('<I', bmp, 10)
        width, height, _, bits = unpack_from('<iiHH', bmp, 18)
        assert (width, height, bits) == (400, 254, 32)
        return bmp[offset + (height - 30) * width * 4:offset + height * width * 4]

    assert heading('fresh.bmp') != heading('released.bmp')
    phases = [(28 + 4 * i, f'focus-{i}.bmp') for i in range(10)]
    session(72, 1, settings + [(67, 'down1')], phases + [(71, 'unfocused.bmp')])
    assert all(heading(name) == heading('unfocused.bmp') for _, name in phases)

    # Back from Audio restores the selected tile at the same glow phase.
    session(120, 1, settings + [(30, 'right1'), (36, 'punch1'), (85, 'block1')],
            [(32, 'audio-tile.bmp'), (64, 'audio-options.bmp'), (112, 'audio-return.bmp')])
    assert picture('audio-tile.bmp') == picture('audio-return.bmp')
    assert picture('audio-tile.bmp') != picture('audio-options.bmp')

    gameplay = settings + [(28, 'punch1')]
    session(136, 1, gameplay + [(54, 'right1'), (90, 'down1'), (95, 'left1')],
            [(51, 'defaults.bmp'), (87, 'difficulty.bmp'), (135, 'saved.bmp')])
    assert picture('defaults.bmp') != picture('home.bmp')
    assert picture('defaults.bmp') != picture('difficulty.bmp')

    # After a fresh launch both rows and their values must render exactly as saved.
    session(1540, 4, gameplay + [(52, 'down1'), (60, 'down1'), (65, 'punch1'),
                                 (88, 'block1'), (112, 'block1'), (116, 'up1'), (120, 'start1'),
                                 (340, 'punch1'), (660, 'punch1'), (960, 'punch1')],
            [(51, 'reload-first.bmp'), (55, 'reload-second.bmp')])
    assert picture('difficulty.bmp') != picture('reload-first.bmp')  # second row also changed
    assert picture('saved.bmp') == picture('reload-second.bmp')


    # Play reaches the grid beneath the same closed frame as Settings.
    session(27, 2, [(5, 'start1'), (11, 'punch1')], [(15, 'play-impact.bmp'), (26, 'grid.bmp')])
    assert picture('play-impact.bmp') == picture('door-15.bmp')
    assert picture('grid.bmp') != picture('play-impact.bmp')

    # The controls tabs cover only their panel. Outside it the pixels stay fixed.
    session(72, 1, settings + [(30, 'down1'), (35, 'start1'), (60, 'start1')],
            [(59, 'panel-before.bmp'), (70, 'panel-impact.bmp')])
    before, impact = picture('panel-before.bmp'), picture('panel-impact.bmp')
    off, = unpack_from('<I', before, 10)
    for y in range(254):
        start = off + (253-y)*1600
        a, b = before[start:start+1600], impact[start:start+1600]
        if 27 <= y < 201:
            assert a[:40] == b[:40] and a[1560:] == b[1560:] and a[40:1560] != b[40:1560]
        else:
            assert a == b

    # Before either player picks, only the top badge and the idle player's FREE PLAY line change.
    for player, banner_x in [(1, 283), (2, 43)]:
        def grid(original):
            name = f'grid-{player}-{original}.bmp'
            args = [str(engine), '--headless', '156', '--cmos', '', '--expect-gamestate', '2',
                    '--input', f'5,4,start{player}', '--shot', '155', name]
            if original:
                if reference != engine:
                    args[0] = str(reference)
                args.append('--no-natives')
            subprocess.run(args, cwd=directory, stdout=subprocess.DEVNULL, check=True)
            bmp = picture(name)
            offset, = unpack_from('<I', bmp, 10)
            return memoryview(bmp)[offset:].cast('I')

        baseline, current = grid(True), grid(False)
        changes = [(i % 400, 253 - i // 400) for i, (a, b) in enumerate(zip(baseline, current)) if a != b]
        badge = [(x, y) for x, y in changes if 176 <= x <= 224 and y < 17]
        banner = [(x, y) for x, y in changes if banner_x <= x < banner_x + 76 and 116 <= y <= 135]
        # On the port's select screen the native labels are identical to the original's; the
        # experiments' build drew them itself and this compared those pixels.
        assert not changes or (badge and banner and len(changes) == len(badge) + len(banner))
