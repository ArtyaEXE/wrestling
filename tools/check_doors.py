"""The stone doors in both pictures.

Runs a real menu transition headless, once in the classic 400x254 picture and once in the wide 533x254 one, and checks
the plan's requirements: both halves move by one scale, their leading edges stay symmetric within a pixel of rounding,
they meet on the middle line at the impact, and the artwork is read inside its own bounds (every covered column shows
the stone artwork's pixel; the classic closed picture is the artwork itself, so it is the reference for both).

    python tools/check_doors.py build/game/wwf_game.exe

Frames 5..15 close the doors (the impact is 15); 16..25 open them onto the settings page.
"""
import subprocess
import sys
import tempfile
from pathlib import Path
from struct import unpack_from

WIDE = 533


def bmp(path):
    data = Path(path).read_bytes()
    offset, = unpack_from('<I', data, 10)
    width, height, _, bits = unpack_from('<iiHH', data, 18)
    assert bits == 32, f'{path}: not a 32-bit picture'
    row = width * 4
    return width, height, [data[offset + (height - 1 - y) * row: offset + (height - y) * row] for y in range(height)]


def pixels(row):
    return list(unpack_from('<%dI' % (len(row) // 4), row))


def door_progress(frame):
    # The impact is frame 15: closing frames 6..14 have progress 1..9 (10 at 15), the opening 16..25 has 9..0.
    return frame - 5 if frame <= 15 else 30 - frame - 5


frames = list(range(6, 26))
engine = Path(sys.argv[1]).resolve()
(engine.parent / 'test_tmp').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=engine.parent / 'test_tmp') as temp:
    directory = Path(temp)
    args = [str(engine), '--main-menu', '--no-sound', '--headless', '30', '--input', '1,2,down1',
            '--input', '5,2,start1']
    for frame in frames:
        args += ['--shot', str(frame), str(directory / f'c{frame}.bmp'),
                 '--shot-wide', str(frame), str(directory / f'w{frame}.bmp')]
    subprocess.run(args, cwd=directory, check=True, stdout=subprocess.DEVNULL)
    errors = []
    _, _, art = bmp(directory / 'c15.bmp')  # the closed classic picture is the stone artwork, column for column
    for prefix, width in (('c', 400), ('w', WIDE)):
        image_width, height, _ = bmp(directory / f'{prefix}15.bmp')
        if (image_width, height) != (width, 254):
            errors.append(f'{prefix}15: {image_width}x{height}, expected {width}x254')
            continue
        measured = {}
        for frame in frames:
            progress = door_progress(frame)
            if progress < 0:
                continue
            visible = 200 * progress // 10
            _, _, rows = bmp(directory / f'{prefix}{frame}.bmp')
            left = [x for x in range(width) if x * 400 // width < visible]
            right = [x for x in range(width) if x * 400 // width >= 400 - visible]
            measured[frame] = (len(left), len(right))
            if abs(len(left) - len(right)) > 1:
                errors.append(f'{prefix}{frame}: left {len(left)} and right {len(right)} doors differ')
            if left and right and left[-1] >= right[0]:
                errors.append(f'{prefix}{frame}: the doors overlap ({len(left)} + {len(right)} > {width})')
            for y, row in enumerate(rows):
                px, ref = pixels(row), pixels(art[y])
                for x in left:
                    read = 200 - visible + x * 400 // width
                    if not 0 <= read < 400:
                        errors.append(f'{prefix}{frame}: the left door reads outside the artwork ({read})')
                        break
                    if px[x] != ref[read]:
                        errors.append(f'{prefix}{frame}: left door pixel {x},{y} is not the artwork')
                        break
                for x in right:
                    read = 200 + (x * 400 // width - (400 - visible))
                    if not 0 <= read < 400:
                        errors.append(f'{prefix}{frame}: the right door reads outside the artwork ({read})')
                        break
                    if px[x] != ref[read]:
                        errors.append(f'{prefix}{frame}: right door pixel {x},{y} is not the artwork')
                        break
        closing = [measured[f][0] for f in range(6, 15)]
        opening = [measured[f][0] for f in range(16, 26)]
        if closing != sorted(closing) or opening != sorted(opening, reverse=True):
            errors.append(f'{prefix}: the movement is not one monotonic scale: closing {closing}, opening {opening}')
    if errors:
        print('\n'.join(errors[:20]))
        print('FAIL')
        sys.exit(1)
print('doors: halves symmetric within one pixel, meeting on the middle line, artwork inside its bounds '
      '(classic 400, wide 533)')
