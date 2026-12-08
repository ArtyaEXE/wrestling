"""The training screen sequence (both entries) and the championship control.

Training must go: the mode choice (TRAINING) -> the normal pair presentation -> the match, with no championship title
intro (the INTERCONTINENTAL banner) and no ladder. The championship control keeps its intro. The banner is detected in
the frames' top rows by its strong red; the pair presentation and the card screen have none.

    python engine/tests/training_route.py build/game/wwf_game.exe
"""
import subprocess
import sys
import tempfile
from pathlib import Path
from struct import unpack_from


def bmp(path):
    data = Path(path).read_bytes()
    offset, = unpack_from('<I', data, 10)
    width, height, _, bits = unpack_from('<iiHH', data, 18)
    assert bits == 32, f'{path}: not a 32-bit picture'
    row = width * 4
    return width, height, [data[offset + (height - 1 - y) * row: offset + (height - y) * row] for y in range(height)]


def top_red(path):
    width, _, rows = bmp(path)
    red = 0
    for y in range(min(40, len(rows))):
        row = rows[y]
        for x in range(width):
            b, g, r = row[x * 4], row[x * 4 + 1], row[x * 4 + 2]
            if r > 140 and g < 90 and b < 90:
                red += 1
    return red / float(width * 40)


engine = Path(sys.argv[1]).resolve()
(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    d = Path(temp)

    def run(name, inputs, shots):
        args = [str(engine), '--main-menu', '--no-sound', '--headless', '800']
        for frame, key in inputs:
            args += ['--input', f'{frame},3,{key}']
        for frame, shot in shots:
            args += ['--shot', str(frame), shot]
        r = subprocess.run(args, cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 0, f'{name}: exit {r.returncode}\n{r.stdout[-400:]}'

    # Training after Play: the mode choice, the pair presentation, the match.
    run('training-play', [(5, 'start1'), (245, 'punch1'), (305, 'down1'), (315, 'down1'), (345, 'punch1')],
        [(380, 'play-mode.bmp'), (440, 'play-pair.bmp'), (560, 'play-pair2.bmp'), (680, 'play-cards.bmp'),
         (740, 'play-match.bmp')])
    # Training from the main menu (the third choice is preselected there).
    run('training-menu', [(5, 'right1'), (15, 'punch1'), (25, 'start1'), (245, 'punch1'), (345, 'punch1')],
        [(380, 'menu-mode.bmp'), (440, 'menu-pair.bmp'), (740, 'menu-match.bmp')])
    # The championship control: its title intro must stay.
    run('championship', [(5, 'start1'), (245, 'punch1'), (345, 'punch1')],
        [(380, 'champ-mode.bmp'), (440, 'champ-title.bmp'), (500, 'champ-title2.bmp'), (740, 'champ-match.bmp')])
    for name in ('play-pair', 'play-pair2', 'play-cards', 'menu-pair'):
        assert top_red(d / f'{name}.bmp') < 0.03, f'{name}: a championship banner is in the training sequence'
    for name in ('champ-title', 'champ-title2'):
        assert top_red(d / f'{name}.bmp') > 0.03, f'{name}: the championship lost its title intro'
    # The two entries reach their own match frames; the mode screens are not the pair presentation.
    assert (d / 'play-match.bmp').read_bytes() != (d / 'play-pair.bmp').read_bytes()
    assert (d / 'menu-match.bmp').read_bytes() != (d / 'menu-pair.bmp').read_bytes()
print('training route: both entries reach the pair presentation and the match without the championship banner '
      '(the championship control keeps it)')
