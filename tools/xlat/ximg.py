"""Our image table generator (T2 of docs/TRANSLATOR.md): the tables the original image tools (loadw, wwfld) made and
the source release lacks, from the art libraries (.IMG, .BDD) and the LOD scripts:

    *.TBL       image headers (assembler source)        *.GLO       their globals
    <WR>.SEQ    wrestler animation sequences             IMGPAL.ASM  the palettes
    BGNDTBL.ASM the background tables, pointed at the .BDD pieces     BGNDTBL.GLO
    imgrom.txt  the image ROM map for the engine: "sag width height library index name"

    python tools/xlat/ximg.py [--orig DIR] [--out DIR]

The image ROM is synthetic (the original image ROM layout is not in the source): every image gets its own address
from 0x10000000, 256-bit aligned, in the order the build selects them. Every wrestler frame is one
piece (IPCOUNT 1; the real image ROM keeps the split: to audit).
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))

BUILD_LODS = ['MAIN', 'BAM', 'BRET', 'DOINK', 'LEX', 'RAZOR', 'SHAWN', 'TAKER', 'YOKO', 'MISC']  # orig LD.BAT
WRESTLER_LODS = {'BAM', 'BRET', 'DOINK', 'LEX', 'RAZOR', 'SHAWN', 'TAKER', 'YOKO'}
IMGROM_BASE, IMGROM_ALIGN = 0x10000000, 256
SYMBOL = re.compile(r'^[A-Za-z_][A-Za-z0-9_$]*$')


def w16(v):
    return v & 0xFFFF


def s8(b):
    return b - 256 if b > 127 else b


# ------------------------------------------------------------------ the art libraries

class Palette:
    def __init__(self, name, bitspix, colors):
        self.name, self.bitspix, self.colors = name, bitspix, colors


class Img:
    pass


class Lib:
    """A .IMG library (docs/IMG_FORMAT.md of the reference: header, image records, palette records, editor chunks,
    point tables)."""

    def __init__(self, path):
        self.file = os.path.basename(path).upper()
        d = open(path, 'rb').read()
        self.images, self.palettes, self.pttbls = [], [], []
        self.by_name, self.by_upper = {}, {}
        if len(d) < 28:
            return
        count, pcount, oset, version = struct.unpack_from('<HHIH', d, 0)
        rec = 42 if version == 0 else 50
        npal = max(pcount - 3, 0)
        for j in range(npal):
            o = oset + count * rec + j * 26
            name = d[o:o + 10].split(b'\0')[0].decode('latin-1')
            _flags, bits, n, coff = struct.unpack_from('<BBHI', d, o + 10)
            self.palettes.append(Palette(name, bits, list(struct.unpack_from(f'<{n}H', d, coff))))
        top = -1
        for i in range(count):
            o = oset + i * rec
            im = Img()
            im.index = i
            im.name = d[o:o + 16].split(b'\0')[0].decode('latin-1')
            if version == 0:
                im.anix, im.aniy, im.w, im.h, pal, _off = struct.unpack_from('<hhHHHI', d, o + 16)
                im.ani2, im.pttbl = (-1, -1, -1), 0xFFFF
            else:
                _fl, im.anix, im.aniy, im.w, im.h, pal, _off = struct.unpack_from('<HhhHHHI', d, o + 16)
                a2x, a2y, a2z, _frame, im.pttbl, _opals = struct.unpack_from('<hhhHHH', d, o + 38)
                im.ani2 = (a2x, a2y, a2z)
            im.palette = self.palettes[pal - 3] if 3 <= pal < 3 + npal else None
            if im.pttbl != 0xFFFF:
                top = max(top, im.pttbl)
            self.images.append(im)
            self.by_name.setdefault(im.name, im)
            self.by_upper.setdefault(im.name.upper(), im)
        # the editor's sequence and script chunks (98 + 18 * n bytes each) after the palettes, then the point tables
        pos = oset + count * rec + npal * 26
        if version != 0:
            nseq, nscr = struct.unpack_from('<HH', d, 10)
            for _ in range(nseq + nscr):
                pos += 98 + 18 * struct.unpack_from('<H', d, pos + 18)[0]
        self.pttbls = [d[pos + k * 40:pos + k * 40 + 40] for k in range(top + 1)]

    def find(self, name):
        return self.by_name.get(name) or self.by_upper.get(name.upper())

    def pttbl(self, im):
        if im.pttbl == 0xFFFF or im.pttbl >= len(self.pttbls):
            return None
        return self.pttbls[im.pttbl]


class LodEntry:
    def __init__(self, file, line, ihdr, asm, glo):
        self.file, self.line, self.ihdr, self.asm, self.glo = file, line, ihdr, asm, glo
        self.names = []


def read_lod(path):
    """A LOD script: IHDR (the header fields), ASM> / GLO> (the output files), a library per line (*.img), its
    selection on "--->" lines (none: the whole library). Other directives (BBB>, FRM>, toggles) do not select images."""
    out = []
    ihdr, asm, glo, last = [], None, None, None
    text = open(path, 'rb').read().decode('latin-1').replace('\r', '')
    for n, raw in enumerate(text.split('\n'), 1):
        s = raw.strip()
        if not s or s.startswith(';'):
            continue
        if s.startswith('--->'):
            if last is not None:
                last.names += [x.strip() for x in s[4:].split(',') if x.strip()]
            continue
        m = re.match(r'^(\S\S\S)>\s*(.*)$', s)
        if m:
            d, arg = m.group(1).upper(), m.group(2).strip()
            if d == 'ASM':
                asm = arg
            elif d == 'GLO':
                glo = arg
            elif d in ('BBB', 'FRM'):
                last = None
            continue
        if s.upper().startswith('IHDR'):
            ihdr = [f.split(':')[0].strip().upper() for f in s[4:].split(',') if f.strip()]
            continue
        if s.lower().endswith('.img'):
            last = LodEntry(re.split(r'[\\/]', s)[-1], n, list(ihdr), asm, glo)
            out.append(last)
    return out


# ------------------------------------------------------------------ the generator

class Gen:
    def __init__(self, orig, out):
        self.orig, self.out = orig, out
        self.imgdir = os.path.join(orig, 'IMG')
        self.files = {f.upper(): f for f in os.listdir(self.imgdir)}
        self.libs = {}            # upper name -> Lib (in the order first used)
        self.sag = {}             # (file, index) -> address
        self.next_sag = IMGROM_BASE
        self.labels = {}          # label -> (lib, image)
        self.tbl = {}             # TBL name -> lines
        self.glo = {}             # GLO name -> set of labels
        self.pal_used = {}        # palette name -> Palette (headers that name one)
        self.bg = {}              # (bdd, ordinal) -> (w, h)
        self.warnings = []

    def lib(self, name):
        key = os.path.basename(name).upper()
        if key not in self.libs:
            f = self.files.get(key)
            self.libs[key] = Lib(os.path.join(self.imgdir, f)) if f else None
            if not f:
                self.warnings.append(f'missing library {key}')
        return self.libs[key]

    def alloc(self, key, w, h):
        if key not in self.sag:
            self.sag[key] = self.next_sag
            self.next_sag += (w * h * 8 + IMGROM_ALIGN - 1) // IMGROM_ALIGN * IMGROM_ALIGN
        return self.sag[key]

    def header(self, label, lib, im, fields):
        """A standard image header, the fields in the IHDR order."""
        out = [f'{label}:']
        for f in fields:
            if f == 'SIZX':
                out.append(f'\t.word\t{im.w}')
            elif f == 'SIZY':
                out.append(f'\t.word\t{im.h}')
            elif f == 'ANIX':
                out.append(f'\t.word\t{w16(im.anix)}')
            elif f == 'ANIY':
                out.append(f'\t.word\t{w16(im.aniy)}')
            elif f == 'SAG':
                out.append(f'\t.long\t0{self.alloc((lib.file, im.index), im.w, im.h):X}H')
            elif f == 'CTRL':
                out.append('\t.word\t0')  # 8 bits a pixel, no compression
            elif f == 'PAL':
                if im.palette is not None:
                    self.pal_used.setdefault(im.palette.name, im.palette)
                    out.append(f'\t.long\t{im.palette.name}')
                else:
                    out.append('\t.long\t0')
            else:  # PWRD1..3, PT3Y: not read by the game
                out.append('\t.word\t0')
        return out

    def frame(self, label, lib, im):
        """A wrestler frame (SYS.EQU): IPCOUNT, one piece (the whole image), the second anchor, the hit box from the
        image's point table (signed left/top in image pixels -> from the anchor, width, height)."""
        t = lib.pttbl(im)
        box = (0, 0, 0, 0)
        if t is not None and any(t[36:40]):
            box = (s8(t[36]) - im.anix, s8(t[37]) - im.aniy, t[38], t[39])
        a2x, a2y, a2z = im.ani2
        return ['\t.word\t1', f'{label}:', f'\t.word\t{im.w},{im.h},{w16(im.anix)},{w16(im.aniy)}',
                f'\t.long\t0{self.alloc((lib.file, im.index), im.w, im.h):X}H', '\t.word\t0',
                f'\t.word\t{w16(a2x)},{w16(a2y)},{w16(a2z)},0',
                f'\t.word\t{w16(box[0])},{w16(box[1])},{box[2]},{box[3]}']

    def run_lod(self, name):
        wrestler = name in WRESTLER_LODS
        for e in read_lod(os.path.join(self.imgdir, self.files[name + '.LOD'])):
            lib = self.lib(e.file)
            if lib is None:
                continue
            if e.names:
                picks = []
                for n in e.names:
                    im = lib.find(n)
                    if im is None:
                        self.warnings.append(f'{name}.LOD:{e.line}: {n} not in {lib.file}')
                    else:
                        picks.append((n, im))
            else:
                picks = [(im.name, im) for im in lib.images]
            if not e.asm:
                continue
            tbl = self.tbl.setdefault(e.asm.upper(), [])
            glo = self.glo.setdefault(e.glo.upper(), set()) if e.glo else None
            for label, im in picks:
                if not SYMBOL.match(label) or label in self.labels:
                    continue  # loadw wrote each label once (the first selection)
                self.labels[label] = (lib, im)
                tbl += self.frame(label, lib, im) if wrestler or 'PWRD1' in e.ihdr else self.header(label, lib, im, e.ihdr)
                if glo is not None:
                    glo.add(label)
                    if im.palette is not None and 'PAL' in e.ihdr:
                        glo.add(im.palette.name)

    def sequences(self, name):
        """<WR>.SEQ: the frames <SEQ><nn> of the libraries wwfld was given (<WR>.BAT) as tables: the count, then a
        long per frame (0 where the build did not load it)."""
        bat = open(os.path.join(self.imgdir, self.files[name + '.BAT']), 'rb').read().decode('latin-1')
        seqs = {}
        for f in re.search(r'wwfld\s+\S+\s+(.*)', bat).group(1).split():
            lib = self.lib(f if f.lower().endswith('.img') else f + '.img')
            if lib is None:
                continue
            for im in lib.images:
                m = re.match(r'^([A-Za-z0-9_]+?)(\d\d)$', im.name)
                if m:
                    seqs.setdefault(m.group(1), {})[int(m.group(2))] = im.name
        out = []
        for s in sorted(seqs):
            frames = seqs[s]
            n = max(frames)
            out += [f'\t.global\t{s}', f'{s}:', f'\t.long\t{n}']
            for k in range(1, n + 1):
                lab = frames.get(k)
                out.append(f'\t.long\t{lab}' if lab in self.labels else '\t.long\t0')
        return out

    def palettes(self, defined):
        """IMGPAL.ASM: every palette of every library used (those the headers name first), except the ones the
        hand-written modules define."""
        out = ['\t.FILE "imgpal.asm"', '\t.OPTION B,D,L,T', '', '\t.include imgtbl.glo', '\t.DATA', '\t.even', '']
        pals = dict(self.pal_used)
        for lib in self.libs.values():
            if lib is not None:
                for p in lib.palettes:
                    pals.setdefault(p.name, p)
        emitted = set()
        for name, p in pals.items():
            if name in defined or name in emitted or not SYMBOL.match(name):
                continue
            emitted.add(name)
            out += [f'{name}:', f'\t.word\t {len(p.colors)}']
            for i in range(0, len(p.colors), 8):
                out.append('\t.word\t' + ','.join(f'0{c:X}H' for c in p.colors[i:i + 8]))
            out.append('')
        return out, emitted

    def bdd_dims(self, f):
        d = open(os.path.join(self.imgdir, f), 'rb').read()
        pos = d.index(b'\n') + 1
        dims = []
        for _ in range(int(d[:pos].split()[0])):
            e = d.index(b'\n', pos)
            parts = d[pos:e].split()
            w, h = int(parts[1]), int(parts[2])
            dims.append((w, h))
            pos = e + 1 + w * h
        return dims

    def backgrounds(self):
        """BGNDTBL.ASM (the original loadw output) with each header group (...HDRS) pointed at the .BDD whose
        pieces have the same sizes: the SAG a synthetic address, the CTRL's bits per pixel and compression cleared."""
        lines = open(os.path.join(self.orig, 'BGNDTBL.ASM'), 'rb').read().decode('latin-1').replace('\r', '').split('\n')
        groups, cur = {}, None
        for ln in lines:
            m = re.match(r'^([A-Za-z0-9_]+):', ln)
            if m:
                cur = m.group(1) if m.group(1).endswith('HDRS') else None
                if cur:
                    groups[cur] = []
                continue
            m = re.match(r'^\s*\.word\s+(\d+)\s*,\s*(\d+)', ln)
            if cur and m:
                groups[cur].append((int(m.group(1)), int(m.group(2))))
        bdds = {f.upper(): self.bdd_dims(f) for f in self.files.values() if f.upper().endswith('.BDD')}
        match = {}
        for g, dims in groups.items():
            cands = sorted(b for b, d in bdds.items() if d == dims)
            if cands:
                match[g] = cands[0]
            else:
                self.warnings.append(f'background group {g}: no .BDD matches')
        out, cur, ordinal, want_ctrl = [], None, 0, False
        for ln in lines:
            m = re.match(r'^([A-Za-z0-9_]+):', ln)
            if m:
                cur = m.group(1) if m.group(1) in match else None
                ordinal = 0
                out.append(ln)
                continue
            if cur and re.match(r'^\s*\.long\s', ln):
                bdd = match[cur]
                w, h = bdds[bdd][ordinal]
                if (bdd, ordinal) not in self.sag:
                    self.bg[(bdd, ordinal)] = (w, h)
                a = self.alloc((bdd, ordinal), w, h)
                out.append(f'\t.long\t0{a:X}H\t;{bdd} #{ordinal}')
                ordinal += 1
                want_ctrl = True
                continue
            m = re.match(r'^(\s*\.word\s+)([0-9A-Fa-f]+[hH])(.*)$', ln)
            if cur and want_ctrl and m:
                out.append(f'{m.group(1)}0{int(m.group(2)[:-1], 16) & 0x807F:X}H{m.group(3)}')
                want_ctrl = False
                continue
            out.append(ln)
        return out

    def write(self, name, lines):
        with open(os.path.join(self.out, name), 'w', newline='\n') as f:
            f.write('; generated by tools/xlat/ximg.py - do not edit\n' + '\n'.join(lines) + '\n')

    def defined_elsewhere(self):
        """The symbols the hand-written modules define (the palettes in WRESPAL.ASM...): assembled with our
        assembler against the tables written so far (IMGPAL itself left out)."""
        import xasm
        asm = xasm.Assembler(self.orig, self.out)
        names = set()
        for mod in xasm.link_list(os.path.join(self.orig, 'WRESTLE.CMD')):
            if mod.upper() == 'IMGPAL':
                continue
            try:
                m = asm.module(mod)
            except Exception:  # noqa: BLE001 - a module that does not assemble here still names what it got to
                m = asm.modules[-1] if asm.modules and asm.modules[-1].name == mod else None
            if m is not None:
                names |= set(m.labels) | set(m.consts)
        return names

    def run(self):
        os.makedirs(self.out, exist_ok=True)
        for lod in BUILD_LODS:
            self.run_lod(lod)
        seq = {lod: self.sequences(lod) for lod in sorted(WRESTLER_LODS)}
        for name, lines in self.tbl.items():
            self.write(name, ['\t.even'] + lines)
        for name, labels in self.glo.items():
            self.write(name, [f'\t.globl\t{x}' for x in sorted(labels)])
        for lod, lines in seq.items():
            self.write(f'{lod}.SEQ', lines)
        names = set()
        for mod in ('BGNDTBL.ASM', 'BGNDPAL.ASM'):
            p = os.path.join(self.orig, mod)
            if os.path.exists(p):
                names |= set(re.findall(r'^([A-Za-z_][A-Za-z0-9_]*):', open(p, 'rb').read().decode('latin-1'), re.M))
        self.write('BGNDTBL.GLO', [f'\t.globl\t{x}' for x in sorted(names)])
        # IMGTBL.GLO and IMGPAL.ASM need the palettes the other modules define: a first IMGTBL.GLO without them
        self.write('IMGTBL.GLO', [f'\t.globl\t{x}' for x in sorted(self.labels)])
        bg_lines = self.backgrounds()
        self.write('BGNDTBL.ASM', bg_lines)
        pal_lines, pal_names = self.palettes(self.defined_elsewhere())
        self.write('IMGTBL.GLO', [f'\t.globl\t{x}' for x in sorted(set(self.labels) | pal_names)])
        self.write('IMGPAL.ASM', pal_lines)
        with open(os.path.join(self.out, 'imgrom.txt'), 'w', newline='\n') as f:
            f.write('# sag width height library index name\n')
            for (file, index), a in sorted(self.sag.items(), key=lambda kv: kv[1]):
                if file.endswith('.BDD'):
                    w, h = self.bg[(file, index)]
                    f.write(f'{a:08X} {w} {h} {file} {index} {file[:-4]}_{index}\n')
                else:
                    im = self.libs[file].images[index]
                    f.write(f'{a:08X} {im.w} {im.h} {file} {index} {im.name}\n')


def main(argv):
    orig = argv[argv.index('--orig') + 1] if '--orig' in argv else os.path.join(ROOT, 'third_party', 'orig')
    out = argv[argv.index('--out') + 1] if '--out' in argv else os.path.join(ROOT, 'build', 'xlat', 'gen')
    g = Gen(orig, out)
    g.run()
    print(f'image labels {len(g.labels)}, images in the ROM map {len(g.sag)}, tables {len(g.tbl)}, '
          f'warnings {len(g.warnings)}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
