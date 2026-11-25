"""The addresses of one layout of the program in another: both are assembled (tools/xlat/xasm.py), each statement (an
instruction, data, a label, reserved space) is found in the other by its place in the original source, and the
addresses and local label names the engine's native code knows (natives.txt, engine/src/native/*) are rewritten.

A statement's place: its module, the line of the source file as it is (lines an edit added have none: they are not in
the other layout or only there), the macro or loop lines inside, and the how-many-th time the same place is assembled.

    python tools/xlat/xremap.py --old-extras FILE|none --new-extras FILE|none [--report] [--write FILE...]

--report lists what does not map; --write rewrites the files (hex constants 0xFFxxxxxx / 0x01xxxxxx and
"__blkN#name" strings). A constant inside a statement maps to the same offset of its counterpart when both have the
same size (only byte-aligned values inside data: masks and XY constants are not addresses; write XY constants as
0xFF9Cu << 16 so they are left alone).
"""
import bisect
import os
import re
import sys

sys.path.insert(0, os.path.dirname(__file__))
import xasm  # noqa: E402

ROOT = xasm.ROOT
GEN = os.path.join(ROOT, 'build', 'engine', 'xlat', 'gen')  # the image tables (tools/xlat/ximg.py)
LOC = re.compile(r'^([^:>(]+):(\d+)(.*)$')


def build(extras):
    asm = xasm.assemble(gen=GEN, extras=None if extras in (None, 'none') else extras)
    return asm


def place(files, loc):
    """The statement's place in the files as they are, or None when an edit added it."""
    m = LOC.match(loc)
    if not m:
        return loc
    f, n, rest = m.group(1), int(m.group(2)), m.group(3)
    origin = files.origin.get(f.lower())
    if origin is not None:
        n = origin[n - 1]
        if not n:
            return None
    return f'{f}:{n}{rest}'


def statements(asm):
    """{(module, place, nth): (address, size bits, kind, label name or None)}"""
    out = {}
    for mod in asm.modules:
        seen = {}
        for st in mod.stmts:
            p = place(asm.files, st.loc)
            if p is None:
                continue
            kind = st.kind
            if kind == 'label':
                if st.arg.startswith('__here'):
                    continue
                addr, size, name = mod.label_value(st.arg), 0, st.arg
            elif kind in ('insn', 'data', 'space', 'align'):
                addr, size, name = mod.pc_of(st), st.size, None
            else:
                continue
            key0 = (mod.name, p, kind)
            k = seen.get(key0, 0)
            seen[key0] = k + 1
            out[(mod.name, p, kind, k)] = (addr, size, kind, name)
    return out


class Remap:
    def __init__(self, old, new):
        so, sn = statements(old), statements(new)
        self.addr = {}       # old start -> new start (statements with a counterpart)
        self.spans = []      # (old start, old end, new start) of same-size counterparts
        self.names = {}      # old label name -> new
        self.gone = []       # old statements with no counterpart
        self.labels_old = {}
        for key, (a, size, kind, name) in so.items():
            if kind == 'label':
                self.labels_old[name] = a
            t = sn.get(key)
            if t is None:
                if kind in ('insn', 'data'):
                    self.gone.append((a, key))
                continue
            if kind == 'label':
                if name != t[3]:
                    self.names[name] = t[3]
                self.addr.setdefault(a, t[0])
                continue
            if kind in ('insn', 'data') or size:
                self.addr.setdefault(a, t[0])
                if size and size == t[1] and kind in ('data', 'space'):
                    self.spans.append((a, a + size, t[0]))  # bit addresses
        self.spans.sort()
        self.starts = [s[0] for s in self.spans]
        self.new_stmts = sn

    def map(self, a):
        """The address in the new layout, None if a is not one: a statement's start, or a byte inside data (masks and
        XY constants that happen to fall inside data are not byte aligned, mostly; the rest needs a look)."""
        if a in self.addr:
            return self.addr[a]
        if a & 7:
            return None
        i = bisect.bisect_right(self.starts, a) - 1
        if i >= 0 and self.spans[i][0] <= a < self.spans[i][1]:
            return self.spans[i][2] + (a - self.spans[i][0])
        return None


HEX = re.compile(r'\b0x(FF[0-9A-Fa-f]{6}|01[0-9A-Fa-f]{6})(u?)\b')
BLK = re.compile(r'__blk\d+#\w+')


def rewrite(path, rm, report):
    text = open(path, encoding='utf-8', newline='').read()
    bad = []

    def hexrep(m):
        a = int(m.group(1), 16)
        b = rm.map(a)
        if b is None:
            bad.append(f'0x{a:08X}')
            return m.group(0)
        return f'0x{b:08X}{m.group(2)}'

    def namerep(m):
        return rm.names.get(m.group(0), m.group(0))

    new = HEX.sub(hexrep, text)
    new = BLK.sub(namerep, new)
    if bad:
        report.append(f'{os.path.relpath(path, ROOT)}: {len(bad)} unmapped: ' + ' '.join(sorted(set(bad))[:40]))
    if new != text:
        open(path, 'w', encoding='utf-8', newline='').write(new)
        return True
    return False


def main(argv):
    def arg(name, default=None):
        return argv[argv.index(name) + 1] if name in argv else default

    old = build(arg('--old-extras'))
    new = build(arg('--new-extras'))
    rm = Remap(old, new)
    moved = sum(1 for a, b in rm.addr.items() if a != b)
    print(f'{len(rm.addr)} addresses ({moved} moved), {len(rm.names)} names renamed, '
          f'{len(rm.gone)} statements only in the old layout')
    if '--report' in argv:
        for a, key in sorted(rm.gone)[:400]:
            print(f'  gone {a:08X} {key}')
        for a, b in sorted(rm.names.items())[:200]:
            print(f'  name {a} -> {b}')
    if '--write' in argv:
        files = argv[argv.index('--write') + 1:]
        report = []
        n = sum(1 for p in files if rewrite(p, rm, report))
        print(f'{n} files rewritten')
        for r in report:
            print(r)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
