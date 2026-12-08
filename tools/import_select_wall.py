"""Convert a 25:16 stone wall PNG to the six WWFSELBK pieces used by Character Select."""
import argparse
from functools import lru_cache
from pathlib import Path
import struct
import subprocess


ROOT = Path(__file__).resolve().parents[1]
WIDTH, HEIGHT = 400, 256
# Source rectangles in the 400 x 256 wall. The lower two bands overlap at y=251.
TILES = [(2, 0, 0, 204, 133), (3, 0, 133, 204, 119), (4, 0, 251, 204, 5),
         (10, 204, 0, 196, 133), (11, 204, 133, 196, 119), (12, 204, 251, 196, 5)]


def wall_palette():
    library = (ROOT / 'third_party/orig/IMG/WWFSELBK.BDD').read_bytes()
    # Background libraries store named RGB555 palettes after the last piece.
    start = library.rindex(b'CSELBK_P ') + len(b'CSELBK_P ')
    end = library.index(b'\n', start)
    count = int(library[start:end])
    colors = struct.unpack_from(f'<{count}H', library, end + 1)
    return [tuple(round((color >> shift & 31) * 255 / 31) for shift in (10, 5, 0)) for color in colors]


def convert(source):
    with source.open('rb') as stream:
        header = stream.read(24)
    if len(header) != 24 or not header.startswith(b'\x89PNG\r\n\x1a\n'):
        raise ValueError('Expected a PNG image')
    w, h = struct.unpack_from('>II', header, 16)
    if w * HEIGHT != h * WIDTH:
        raise ValueError('Expected the proportions of the 400 x 256 wall')
    rgba = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', str(source), '-frames:v', '1',
                           '-vf', f'scale={WIDTH}:{HEIGHT}:flags=area', '-pix_fmt', 'rgba', '-f', 'rawvideo', '-'],
                          check=True, stdout=subprocess.PIPE).stdout
    if len(rgba) != WIDTH * HEIGHT * 4 or min(rgba[3::4]) != 255:
        raise ValueError('Expected an opaque background')
    palette = wall_palette()

    @lru_cache(None)
    def nearest(r, g, b):
        def distance(index):
            pr, pg, pb = palette[index]
            return 3 * (r - pr) ** 2 + 6 * (g - pg) ** 2 + 2 * (b - pb) ** 2
        return min(range(1, len(palette)), key=distance)

    wall = bytes(nearest(*rgba[i:i + 3]) for i in range(0, len(rgba), 4))
    pieces = bytearray(f'{len(TILES)}\n'.encode())
    for record, x, y, w, h in TILES:
        pieces.extend(f'{record:x} {w} {h} 0\n'.encode())
        for row in range(y, y + h):
            start = row * WIDTH + x
            pieces.extend(wall[start:start + w])
    return pieces


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--out', type=Path, default=ROOT / 'engine/art/select-wall.BDD')
    args = parser.parse_args()
    args.out.write_bytes(convert(args.source))
