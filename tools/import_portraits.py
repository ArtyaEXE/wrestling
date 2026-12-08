"""Convert the eight character-select portrait/icon PNG pairs to arcade image pieces.

Usage: python tools/import_portraits.py Character-Select-Portraits.zip
Requires ffmpeg on PATH for PNG decoding and resizing. The game build uses the output directly.
"""
import argparse
from collections import Counter
from functools import lru_cache
from pathlib import Path
import struct
import subprocess
import zipfile

from xlat.ximg import Lib


ROOT = Path(__file__).resolve().parents[1]
ROSTER = {
    'BH': 'Bret-Hart', 'RR': 'Razor-Ramon', 'UN': 'Undertaker', 'YK': 'Yokozuna',
    'SM': 'Shawn-Michaels', 'BM': 'Bam-Bam-Bigelow', 'DK': 'Doink', 'LX': 'Lex-Luger',
}


def resize(archive, wrestler, filename, width, height):
    suffix = f'{wrestler}/{filename}.png'
    matches = [name for name in archive.namelist() if name == suffix or name.endswith('/' + suffix)]
    if len(matches) != 1:
        raise ValueError(f'Expected one {suffix}, found {len(matches)}')
    data = archive.read(matches[0])
    if not data.startswith(b'\x89PNG\r\n\x1a\n') or len(data) < 24:
        raise ValueError(f'Expected a PNG for {suffix}')
    if int.from_bytes(data[16:20], 'big') * height != int.from_bytes(data[20:24], 'big') * width:
        raise ValueError(f'Aspect ratio differs from the {width} x {height} arcade slot for {suffix}')
    # Area filtering averages each HD footprint. Keep RGB premultiplied while shrinking transparent edges.
    args = ['ffmpeg', '-nostdin', '-v', 'error', '-i', 'pipe:0', '-frames:v', '1', '-vf',
            f'format=gbrap,premultiply=inplace=1,scale={width}:{height}:flags=area,unpremultiply=inplace=1',
            '-pix_fmt', 'rgba', '-f', 'rawvideo', 'pipe:1']
    rgba = subprocess.run(args, input=data, stdout=subprocess.PIPE, check=True).stdout
    if len(rgba) != width * height * 4:
        raise ValueError(f'Incomplete image for {suffix}')
    return rgba


def make_palette(histogram, limit):
    """Weighted median cut in the arcade's RGB555 color space."""
    if len(histogram) <= limit:
        return list(histogram)
    weights = (3, 6, 2)
    def box(colors):
        population = sum(histogram[c] for c in colors)
        spans = [max(c[k] for c in colors) - min(c[k] for c in colors) for k in range(3)]
        scores = [weights[k] * span ** 2 for k, span in enumerate(spans)]
        axis = max(range(3), key=scores.__getitem__)
        return population * scores[axis], population, axis, colors

    boxes = [box(list(histogram))]
    while len(boxes) < limit:
        index = max(range(len(boxes)), key=lambda j: boxes[j][0])
        _, population, axis, colors = boxes.pop(index)
        colors.sort(key=lambda color: color[axis])
        count = 0
        for split, color in enumerate(colors[:-1], start=1):
            count += histogram[color]
            if count * 2 >= population:
                break
        boxes.extend((box(colors[:split]), box(colors[split:])))
    return [tuple(round(sum(c[k] * histogram[c] for c in colors) / pop) for k in range(3))
            for _, pop, _, colors in boxes]


def indexed_piece(image, rgba, stride, left=0, top=0):
    colors = []
    for y in range(top, top + image.h):
        start = (y * stride + left) * 4
        for offset in range(start, start + image.w * 4, 4):
            r, g, b, a = rgba[offset:offset + 4]
            colors.append((r >> 3, g >> 3, b >> 3) if a >= 128 else None)
    slots = len(image.palette.colors)
    palette = make_palette(Counter(c for c in colors if c is not None), slots - 1)

    @lru_cache(None)
    def nearest(color):
        r, g, b = color
        def distance(index):
            pr, pg, pb = palette[index]
            return 3 * (r - pr) ** 2 + 6 * (g - pg) ** 2 + 2 * (b - pb) ** 2
        return 1 + min(range(len(palette)), key=distance)

    words = [image.palette.colors[0]] + [r << 10 | g << 5 | b for r, g, b in palette]
    words.extend([0] * (slots - len(words)))
    return bytes(nearest(c) if c is not None else 0 for c in colors), struct.pack(f'<{slots + 1}H', slots, *words)


def convert(archive, portraits, icons, code, wrestler):
    tiles = [portraits.find(f'{code}MUG_{letter}') for letter in 'ABCDEFGH']
    icon = icons.find('CRUT_' + code)
    origin_x = min(-tile.anix for tile in tiles)
    origin_y = min(-tile.aniy for tile in tiles)
    width = max(tile.w - tile.anix for tile in tiles) - origin_x
    height = max(tile.h - tile.aniy for tile in tiles) - origin_y
    portrait = resize(archive, wrestler, 'portrait', width, height)
    pieces = [(tile, indexed_piece(tile, portrait, width, -tile.anix - origin_x, -tile.aniy - origin_y))
              for tile in tiles]
    small = resize(archive, wrestler, 'grid-icon', icon.w, icon.h)
    pieces.append((icon, indexed_piece(icon, small, icon.w)))
    result = bytearray(f'{len(pieces)}\n'.encode())
    palettes = bytearray()
    for index, (piece, (pixels, palette)) in enumerate(pieces):
        result.extend(f'{index:x} {piece.w} {piece.h} 0\n'.encode())
        result.extend(pixels)
        palettes.extend(palette)
    return result, palettes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--img', type=Path, default=ROOT / 'third_party/orig/IMG')
    parser.add_argument('--out', type=Path, default=ROOT / 'engine/art/portraits')
    args = parser.parse_args()
    portraits = Lib(args.img / 'WWFMUGS.IMG')
    icons = Lib(args.img / 'CRUT2.IMG')
    with zipfile.ZipFile(args.archive) as archive:
        bundles = {code: convert(archive, portraits, icons, code, name) for code, name in ROSTER.items()}
    args.out.mkdir(parents=True, exist_ok=True)
    for code, (bundle, palette) in bundles.items():
        (args.out / (code + '.BDD')).write_bytes(bundle)
        (args.out / (code + '.pal')).write_bytes(palette)


if __name__ == '__main__':
    main()
