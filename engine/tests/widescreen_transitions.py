"""Check the wide select gutter, the training layout and the moving stone bars."""

from pathlib import Path
from struct import unpack_from
import subprocess
import sys
import tempfile


def rows(path, width):
    data = path.read_bytes()
    offset, = unpack_from('<I', data, 10)
    assert unpack_from('<iiHH', data, 18) == (width, 254, 1, 32), path
    stride = width * 4
    return [data[base:base + stride] for base in range(offset, offset + stride * 254, stride)]


def plate_columns(image, first, last, red):
    def plate(pixel):
        b, g, r = pixel[:3]
        return r > max(g + 42, b + 40, 65) if red else b > max(r + 25, g + 20, 48)

    return {x - first for x in range(first, last) if sum(plate(row[x * 4:x * 4 + 4]) for row in image[3:22]) >= 5}


def run(engine, parent, route, inputs, frames, covered=None, plate_frames=None, red=False):
    with tempfile.TemporaryDirectory(prefix=route, dir=parent) as temp:
        directory = Path(temp)
        args = [str(engine), '--main-menu', '--no-sound', '--cmos', 'route.cmos', '--headless', str(max(frames) + 2)]
        for keys in inputs:
            args += ['--input', keys]
        for frame in frames:
            args += ['--shot', str(frame), f'{frame}-classic.bmp', '--shot-wide', str(frame), f'{frame}-wide.bmp']
        result = subprocess.run(args, cwd=directory, capture_output=True, text=True, timeout=60)
        assert result.returncode == 0, f'{route}: {result.stderr}\n{result.stdout[-1000:]}'
        stages = set()
        for frame in frames:
            classic = rows(directory / f'{frame}-classic.bmp', 400)
            wide = rows(directory / f'{frame}-wide.bmp', 533)
            if route == 'select':
                assert [row[8:] for row in classic] == [row[68 * 4:466 * 4] for row in wide], frame
                for x in (66, 67):
                    assert sum(row[x * 4:x * 4 + 3] != b'\0\0\0' for row in wide) > 200, (frame, x)
            elif route == 'training':
                assert [row[8:] for row in classic] == [row[68 * 4:466 * 4] for row in wide], frame
            if frame == covered:
                # Closed bars cover the full width in one projection, with no mirrored or stretched-out side strips.
                indices = [4 * (x * 400 // 533) for x in range(533)]
                projected = (b''.join(row[i:i + 4] for i in indices) for row in classic)
                assert sum(expected == actual for expected, actual in zip(projected, wide)) > 200, frame
            if plate_frames is not None:
                x, wide_x = (200, 333) if red else (0, 0)
                original = plate_columns(classic, x, x + 200, red)
                anchored = plate_columns(wide, wide_x, wide_x + 200, red)
                assert len(original) >= plate_frames[frame], (route, frame, 'missing classic plate')
                assert anchored == original, (route, frame, 'plate moved away from screen edge')
            stages.add(b''.join(wide))
        return len(stages)


def check_snapshot(engine, parent, inputs):
    with tempfile.TemporaryDirectory(prefix='bars-snapshot', dir=parent) as temp:
        directory = Path(temp)
        args = [str(engine), '--main-menu', '--no-sound', '--cmos', '']
        for keys in inputs:
            args += ['--input', keys]
        def play(*options):
            return subprocess.run(args + list(options), cwd=directory, capture_output=True, text=True,
                                  check=True, timeout=60)

        play('--headless', '420', '--save-state', '389', 'bars.state', '--shot-wide', '392', 'original.bmp')
        result = play('--headless', '1130', '--load-at', '1100', 'bars.state', '--shot-wide', '1100', 'stale.bmp',
                      '--shot-wide', '1104', 'restored.bmp')
        assert 'load-at 1100: ok' in result.stdout
        assert not (directory / 'stale.bmp').exists()
        assert (directory / 'original.bmp').read_bytes() == (directory / 'restored.bmp').read_bytes()


def main():
    engine = Path(sys.argv[1]).resolve()
    parent = engine.parent / 'test_tmp'
    parent.mkdir(exist_ok=True)
    select = ['5,3,start1', '145,3,start2', '205,3,down1', '225,3,down2']
    assert run(engine, parent, 'select', select, [120, *range(150, 169, 3), 185, 214, 240]) >= 5

    # Championship closes and opens both sets of native sliding bars around the title screen.
    title = ['5,3,start1', '245,3,punch1', '345,3,punch1']
    assert run(engine, parent, 'title', title, list(range(379, 426)), covered=399) >= 20
    check_snapshot(engine, parent, title)

    training = ['5,3,right1', '15,3,punch1', '25,3,start1', '245,3,punch1']
    assert run(engine, parent, 'training', training, list(range(275, 365, 3))) >= 12
    left = ['5,3,start1', '245,3,punch1', '305,3,down1', '315,3,down1', '345,3,punch1',
            '1560,7,up1', '1580,36,right1', '1620,3,punch1', '1700,3,punch1']
    right = ['5,3,start1', '145,3,start2', '245,3,punch1', '265,3,punch2', '345,3,punch1',
             '950,190,left2', '960,700,punch2,14']
    for name, keys, first, red in (('left', left, 1628, False), ('right', right, 1024, True)):
        plates = {first + 4: 20, first + 14: 50, first + 37: 75, first + 83: 75}
        assert run(engine, parent, name, keys, list(plates), plate_frames=plates, red=red) == len(plates)
    print('widescreen: select gutter, full-width stone bars, training cards and both animated match plates')


if __name__ == '__main__':
    main()
