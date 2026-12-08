"""The wide picture's checks that do not need a monitor.

Scenes from the training match, the front menu pages, the result screen: a wide BMP must be 533x254, the classic
picture must still sit unmoved inside it (outside the HUD and banner bands, where the wide layout moves them), and a
screen whose backdrop only covers the classic frame must have that backdrop continued to the edges (no black sides).
The quick-load path (F8) is run through --load-at: right after the load no wide picture may exist (nothing of the old
scene), and the next frame must show the restored scene's wide picture with the classic picture unmoved in it.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from PIL import Image

engine = Path(sys.argv[1]).resolve()
wide_w, wide_h, screen_w = 533, 254, 400
band_top, band_bottom = 60, 225  # the HUD band and the banner band: the wide layout moves those on purpose
wide_left = (wide_w - screen_w) // 2


def run(directory, frames, *options, inputs=()):
    args = [str(engine), '--cmos', 'probe.cmos', '--headless', str(frames), '--main-menu', *options]
    for tick, length, keys in inputs:
        args += ['--input', f'{tick},{length},{keys}']
    return subprocess.run(args, cwd=directory, text=True, capture_output=True)


def pictures(directory):
    return {p.name: p for p in directory.glob('*.bmp')}


def image(path):
    im = Image.open(path).convert('RGB')
    assert im.size == (wide_w, wide_h), (path.name, im.size)
    return im


def centre_moved(wide, classic):
    """Pixels of the classic picture that differ from the same place in the wide one, outside the moved bands."""
    wp, cp = wide.load(), classic.load()
    moved = 0
    for y in range(band_top, band_bottom):
        for x in range(screen_w):
            if cp[x, y] != wp[x + 66, y]:
                moved += 1
    return moved


def margins_black(wide):
    wp = wide.load()
    black = 0
    for x in list(range(66)) + list(range(wide_w - 66, wide_w)):
        for y in range(wide_h):
            if wp[x, y] == (0, 0, 0):
                black += 1
    return black / (132.0 * wide_h)


def scene(directory, frames, shots, *options, inputs=()):
    result = run(directory, frames, *[f for s in shots for f in ('--shot', str(s[0]), s[1] + '-c.bmp',
                                                                    '--shot-wide', str(s[0]), s[1] + '-w.bmp')],
                 *options, inputs=inputs)
    assert result.returncode == 0, result.stderr
    return result


training = [(5, 3, 'start1'), (245, 3, 'punch1'), (305, 3, 'down1'), (315, 3, 'down1'), (345, 3, 'punch1'),
            (1200, 3, 'start2')]
attack = [(1560, 7, 'up1'), (1580, 36, 'right1'), (1620, 3, 'punch1'), (1700, 3, 'punch1')]

(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    directory = Path(temp)
    # 1. The arena in a match, both sides of the camera: the classic picture sits unmoved in the wide one.
    scene(directory, 2100, [(1600, 'arena1600'), (1700, 'arena1700'), (1850, 'arena1850'), (2050, 'arena2050')],
          inputs=training + attack + [(1720, 200, 'right1')])
    for name in ('arena1600', 'arena1700', 'arena1850', 'arena2050'):
        wide, classic = image(directory / f'{name}-w.bmp'), Image.open(directory / f'{name}-c.bmp').convert('RGB')
        assert classic.size == (screen_w, wide_h), (name, classic.size)
        moved = centre_moved(wide, classic)
        assert moved == 0, (name, moved)
        assert margins_black(wide) < 0.5, (name, margins_black(wide))
    print('arena: classic unmoved in the wide picture at 1600/1700/1850/2050, sides filled')

    # Character select uses the original panels, portraits and grid over a wider stone wall.
    # The portrait and thumbnail interiors are opaque, so the stone behind them cannot affect this comparison.
    select_names = ('select1p', 'select2p', 'select_change')
    select_shots = tuple(zip((120, 185, 240), select_names))
    select = scene(directory, 246, select_shots, '--expect-gamestate', '2', '--watch', 'PSTATUS',
                   inputs=[(5, 3, 'start1'), (145, 3, 'start2'), (205, 3, 'down1'), (225, 3, 'down2')])
    assert re.search(r'watch PSTATUS frame \d+ = 0x0*3\b', select.stdout), select.stdout[-1000:]
    portrait_regions = ((28, 40, 137, 166), (268, 40, 374, 166))
    thumbnail_regions = tuple((x, y, x + 27, y + 31) for y in (50, 95, 140, 185) for x in (168, 208))
    previous_portraits = {}
    for name in select_names:
        classic = Image.open(directory / f'{name}-c.bmp').convert('RGB')
        wide = image(directory / f'{name}-w.bmp')
        for left, top, right, bottom in portrait_regions + thumbnail_regions:
            classic_pixels = classic.crop((left, top, right, bottom)).tobytes()
            wide_pixels = wide.crop((left + wide_left, top, right + wide_left, bottom)).tobytes()
            assert wide_pixels == classic_pixels, (name, left, top, right, bottom)
        previous_portraits[name] = tuple(classic.crop(box).tobytes() for box in portrait_regions)
        for left, right in ((0, wide_left), (wide_left + screen_w, wide_w)):
            margin = wide.crop((left, 0, right, wide_h))
            assert sum(p != (0, 0, 0) for p in margin.getdata()) > (right - left) * wide_h * 0.9, (name, left)
    assert all(before != after for before, after in
               zip(previous_portraits['select2p'], previous_portraits['select_change']))
    print('character select: both portraits and grid stay in place as players join and change wrestlers')

    # 2. The front menu pages and the pause screen: the menu's background to the edges, the page's drawing unchanged.
    menu = [(1, 2, 'down1'), (5, 2, 'start1'), (30, 2, 'down1'), (40, 2, 'right1'), (50, 2, 'punch1')]
    scene(directory, 130, [(120, 'menu-main')])
    scene(directory, 70, [(8, 'door8'), (12, 'door12'), (16, 'door16')], inputs=menu[:2])
    scene(directory, 130, [(120, 'menu-display')], inputs=menu)
    scene(directory, 1500, [(1410, 'pause')], inputs=training + attack + [(1400, 3, 'pause')])
    for name in ('menu-main', 'menu-display', 'pause', 'door8', 'door12', 'door16'):
        wide = image(directory / f'{name}-w.bmp')
        if name.startswith('menu') or name == 'pause':
            assert margins_black(wide) < 0.3, (name, margins_black(wide))
    print('menu pages and pause: wide pictures, backgrounds at the edges')

    # 3. The stone doors: at the impact they cover the whole wide picture (no classic side columns left).
    closed = image(directory / 'door12-w.bmp')
    wp = closed.load()
    left_column = sum(1 for y in range(wide_h) if wp[0, y] != (0, 0, 0))
    right_column = sum(1 for y in range(wide_h) if wp[wide_w - 1, y] != (0, 0, 0))
    assert left_column > wide_h * 0.9 and right_column > wide_h * 0.9, (left_column, right_column)
    print('stone doors: fill the wide edges during the transition')

    # 4. The quick load (F8): save in the match, load later; right after it no wide picture of the old scene, the
    # next frame is the restored scene's wide picture with the classic picture unmoved in it.
    saved = run(directory, 1600, '--save-state', '1520', 'match.state', inputs=training)
    assert saved.returncode == 0 and (directory / 'match.state').exists(), saved.stderr
    loaded = run(directory, 1750, '--load-at', '1700', 'match.state', '--shot', '1700', 'load-c.bmp',
                 '--shot-wide', '1700', 'load-w.bmp', '--shot', '1703', 'load1-c.bmp',
                 '--shot-wide', '1703', 'load1-w.bmp', inputs=training)
    assert loaded.returncode == 0, loaded.stderr
    assert 'load-at 1700: ok' in loaded.stdout, loaded.stdout
    assert not (directory / 'load-w.bmp').exists(), 'a wide picture was shown right after the load'
    assert 'cannot write wide picture' in loaded.stderr, loaded.stderr
    next_wide = image(directory / 'load1-w.bmp')
    next_classic = Image.open(directory / 'load1-c.bmp').convert('RGB')
    moved = centre_moved(next_wide, next_classic)
    assert moved == 0, moved
    print('quick load: no stale wide picture after the load; the next frame is the restored scene, classic unmoved')

    # 5. The result screen (a win through the timer): the wall continues to the wide edges.
    result = run(directory, 2200, '--poke', '1450', 'match_time', '0', '--poke', '1960', 'p1winstreak', '1',
                 '--shot-wide', '2100', 'result-w.bmp',
                 inputs=[(5, 3, 'start1'), (245, 3, 'punch1'), (345, 3, 'punch1'), (1200, 3, 'start2')])
    assert result.returncode == 0, result.stderr
    # The result screen's wall art is very dark: its margins are mostly black stone, but its WF logos reach the
    # wide edges (a picture with black side columns would leave the margins completely black).
    assert margins_black(image(directory / 'result-w.bmp')) < 0.99, margins_black(image(directory / 'result-w.bmp'))
    assert margins_black(image(directory / 'result-w.bmp')) < 0.98
    print('result screen: wide, the wall art reaches the edges')

print('wide frame: all checks passed')
