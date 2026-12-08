"""Compose the experimental front menu from the owner's original title artwork."""
import argparse
from pathlib import Path
import struct

from xlat.ximg import Lib


WIDTH, HEIGHT = 400, 254


class Library:
    def __init__(self, path):
        self.library = Lib(path)
        self.palettes = {p.name: p.colors for p in self.library.palettes}
        self.data = path.read_bytes()
        _, _, self.records, self.version = struct.unpack_from('<HHIH', self.data)

    def sprite(self, name, palette_name=None):
        image = self.library.by_name[name]
        size, field = (50, 28) if self.version else (42, 26)
        offset, = struct.unpack_from('<I', self.data, self.records + image.index * size + field)
        stride = (image.w + 3) & ~3
        palette = self.palettes[palette_name] if palette_name else image.palette.colors
        rows = []
        for y in range(image.h):
            start = offset + y * stride
            rows.append([palette[index] if index else None for index in self.data[start:start + image.w]])
        return rows


def paste(canvas, sprite, x, y, width=None, height=None):
    w, h = width or len(sprite[0]), height or len(sprite)
    for j in range(min(h, len(canvas) - y)):
        row = sprite[j * len(sprite) // h]
        for i in range(min(w, len(canvas[0]) - x)):
            color = row[i * len(row) // w]
            if color is not None:
                canvas[y + j][x + i] = color


def label_sprite(font, prefix, text, palette):
    glyphs = [font.sprite(prefix[:-1] + 'PCT' if char == '%' else prefix + char, palette) if char != ' ' else None for char in text]
    width = sum(len(g[0]) if g else 5 for g in glyphs) + len(glyphs) - 1
    rows = [[None] * width for _ in range(max(len(g) for g in glyphs if g))]
    x = 0
    for g in glyphs:
        if g:
            paste(rows, g, x, 0)
        x += (len(g[0]) if g else 5) + 1
    return rows


def write_pixels(stream, rows):
    for row in rows:
        stream.write(struct.pack(f'<{len(row)}H', *(0x8000 if c is None else c for c in row)))


def write_sprite(stream, rows):
    stream.write(struct.pack('<HH', len(rows[0]), len(rows)))
    write_pixels(stream, rows)


def closed_doors(directory):
    # PROGRESS.ASM INIT_BLOC positions after the panels have travelled 200 pixels.
    parts = {'CSELBK_A': (-4, 0), 'CSELBK_C': (-4, 133), 'CSELBK_E': (-4, 252),
             'CSELBK_B': (204, 0), 'CSELBK_D': (204, 133), 'CSELBK_F': (204, 252),
             'CSELBV_A': (196, 0), 'CSELBV_C': (196, 133),
             'CSELBV_B': (200, 0), 'CSELBV_D': (200, 133)}
    canvas = [[None] * WIDTH for _ in range(HEIGHT)]
    library = Lib(directory / 'VS_BK.IMG')
    bundle = Path(__file__).resolve().parents[1] / 'engine/art/matchup-hud.BDD'
    with bundle.open('rb') as stream:
        for _ in range(int(stream.readline())):
            _, w, h, _, name = stream.readline().decode('ascii').split()
            w, h = int(w), int(h)
            indices = stream.read(w * h)
            if name not in parts:
                continue
            x, y = parts.pop(name)
            palette = library.by_name[name].palette.colors
            for j in range(min(h, HEIGHT - y)):
                for i in range(max(0, -x), min(w, WIDTH - x)):
                    index = indices[j * w + i]
                    if index:
                        canvas[y+j][x+i] = palette[index]
    if parts or any(None in row for row in canvas):
        raise ValueError('Incomplete closed stone doors')
    return canvas


def choice_button(library, side, phase):
    # PROGRESS.ASM sel_obj_tbl_t/b: both halves share an animation point with CHOICBK.
    rows = [[None] * 220 for _ in range(96)]
    def layer(name, palette=None):
        image = library.library.by_name[name]
        paste(rows, library.sprite(name, palette), 109 - image.anix, 48 - image.aniy)

    for part in ('A', 'B'):
        if phase < 0:
            layer(f'CHSHD{side}_{part}')
        else:
            palette = f'CHGLW{side}{phase}P' if phase else f'CHGLW{side}_P'
            layer(f'CHOGLO{side}_{part}', palette)
    layer('CHOICBK', 'DPLT_W_P' if phase < 0 else 'DPLT_P2P')
    return rows


def make_menu(directory, output):
    stone = Library(directory / 'AWWFTIT.IMG')
    title = Library(directory / 'TITLESC2.IMG')
    canvas = [[0] * WIDTH for _ in range(HEIGHT)]
    for number, (x, y) in enumerate([(0, 0), (199, 0), (0, 126), (198, 126)], 1):
        paste(canvas, stone.sprite(f'WWFTIT{number}'), x, y)
    banner = [[None] * 389 for _ in range(77)]
    paste(banner, title.sprite('WWFA'), 0, 0)
    paste(banner, title.sprite('WWFB'), 197, 0)
    heading = [[None] * 300 for _ in range(73)]
    paste(heading, title.sprite('SMWWF2'), 126, 0, 48, 28)
    paste(heading, banner, 17, 24, 266, 49)
    large = Library(directory / 'WGSFNT18.IMG')
    small = Library(directory / 'WGSFNT14.IMG')
    choice = Library(directory / 'CHOICEBK.IMG')
    choice.palettes.update(Library(directory / 'GLOWPALS.IMG').palettes)
    arrow = Library(directory / 'ARROW10.IMG').sprite('ARR10_TW')
    with output.open('wb') as stream:
        write_pixels(stream, canvas)
        write_sprite(stream, heading)
        write_sprite(stream, [row[::-1] for row in arrow])
        write_sprite(stream, arrow)
        for side in ('T', 'B'):
            for phase in range(-1, 10):
                write_sprite(stream, choice_button(choice, side, phase))
        # Order shared with FrontMenu. Each label has the original silver and gold palettes.
        for i, text in enumerate(['PLAY', 'SETTINGS', 'DIFFICULTY', 'MATCH SPEED', 'BACK',
                                  *(str(n) for n in range(1, 11)), 'GAMEPLAY', 'AUDIO',
                                  'MASTER VOLUME', 'MUSIC', 'EFFECTS', *(f'{n}%' for n in range(0, 101, 10)),
                                  'PAUSED', 'RESUME', 'CHARACTER SELECT', 'MAIN MENU', 'PRIVATE COOP', 'CONTROLS',
                                  'DISPLAY', 'TRAINING', 'QUIT', 'CONFIRM QUIT', 'MOVE LIST',
                                  *'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789']):
            font, prefix = (large, 'WGSF18_') if i < 2 else (small, 'WGSF14_')
            silver = label_sprite(font, prefix, text, 'WGFS_W_P')
            stream.write(struct.pack('<HH', len(silver[0]), len(silver)))
            write_pixels(stream, silver)
            write_pixels(stream, label_sprite(font, prefix, text, 'WGSF_Y_P'))
        write_pixels(stream, closed_doors(directory))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('directory', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    make_menu(args.directory, args.output)
