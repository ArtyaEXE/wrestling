"""Import the numbered matchup and HUD PNG sheets. Requires ffmpeg only at import time."""
import argparse
import csv
from functools import lru_cache
from itertools import groupby
from pathlib import Path, PurePosixPath
import struct
import subprocess
import zipfile

from xlat.ximg import Lib


ROOT = Path(__file__).resolve().parents[1]
LAYOUT = ROOT / 'tools/art/matchup-hud.csv'


def read_sheet(archive, name, width, height):
    members = [i for i in archive.infolist() if PurePosixPath(i.filename).name == name]
    if len(members) != 1:
        raise ValueError(f'Expected one copy of {name}, found {len(members)}')
    png = archive.read(members[0])
    if not png.startswith(b'\x89PNG\r\n\x1a\n') or len(png) < 24:
        raise ValueError(f'Invalid PNG for {name}')
    w, h = struct.unpack_from('>II', png, 16)
    if w * height != h * width:
        raise ValueError(f'{name} must have the proportions of {width} x {height}')
    filtering = f'format=gbrap,premultiply=inplace=1,scale={width}:{height}:flags=area,unpremultiply=inplace=1'
    rgba = subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', 'pipe:0', '-frames:v', '1',
                           '-vf', filtering, '-pix_fmt', 'rgba', '-f', 'rawvideo', '-'],
                          input=png, stdout=subprocess.PIPE, check=True).stdout
    if len(rgba) != width * height * 4:
        raise ValueError(f'Incomplete sheet: {name}')
    return rgba


@lru_cache(None)
def library(filename):
    return Lib(ROOT / 'third_party/orig/IMG' / filename)


@lru_cache(None)
def color_lookup(words, grayscale):
    palette = [tuple(((w >> k & 31) << 3) | ((w >> k & 31) >> 2) for k in (10, 5, 0)) for w in words]
    indices = [i for i, color in enumerate(palette) if i and (not grayscale or min(color) == max(color))]

    @lru_cache(None)
    def nearest(r, g, b):
        def distance(i):
            pr, pg, pb = palette[i]
            return 3 * (pr-r)**2 + 6 * (pg-g)**2 + 2 * (pb-b)**2
        return min(indices, key=distance)
    return nearest


def convert(archive):
    with LAYOUT.open(encoding='utf-8', newline='') as stream:
        layout = list(csv.DictReader(stream))
    bundle = bytearray(f'{len(layout)}\n'.encode())
    for sheet, group in groupby(layout, key=lambda row: row['sheet']):
        rows = list(group)
        width, height = int(rows[0]['sheet_width']), int(rows[0]['sheet_height'])
        rgba = read_sheet(archive, sheet, width, height)
        for row in rows:
            lib = library(row['library'])
            im = lib.find(row['symbol'])
            x, y = int(row['left']), int(row['top'])
            if not im or not (0 <= x <= width - im.w and 0 <= y <= height - im.h):
                raise ValueError(f"Invalid sprite rectangle for {row['symbol']} on {sheet}")
            # The clock explicitly installs the silver palette for all ten digits, including 8.
            palette = lib.find('WGSF20_0').palette if im.name.startswith('WGSF20_') else im.palette
            nearest = color_lookup(tuple(palette.colors), im.name.startswith('NAM_'))
            pixels = bytearray()
            for j in range(y, y + im.h):
                pos = 4 * (j * width + x)
                for i in range(pos, pos + im.w * 4, 4):
                    r, g, b, a = rgba[i:i+4]
                    pixels.append(nearest(r, g, b) if a >= 128 else 0)
            if not any(pixels):
                raise ValueError(f'Empty sprite: {im.name}')
            bundle.extend(f'{im.index:x} {im.w} {im.h} 0 {im.name}\n'.encode())
            bundle.extend(pixels)
    return bundle


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--out', type=Path, default=ROOT / 'engine/art/matchup-hud.BDD')
    args = parser.parse_args()
    with zipfile.ZipFile(args.archive) as source:
        args.out.write_bytes(convert(source))
