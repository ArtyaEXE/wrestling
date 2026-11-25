"""Our instruction encodings against a real program ROM (the user's L1.30 dump: u54 = low bytes, u63 = high bytes).

The source is not exactly L1.30, so functions are matched one by one: a function's first instruction words (no
absolute addresses in them) are looked up in the real ROM; where found once, each instruction's opcode word is compared
up to the first difference in length (a changed function). Counts per mnemonic say which encodings are proven.

    python -I tools/xlat/check_real_rom.py U54 U63
"""
import collections
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))


def main(argv):
    lo, hi = open(argv[0], 'rb').read(), open(argv[1], 'rb').read()
    real = bytearray(len(lo) * 2)
    real[0::2], real[1::2] = lo, hi
    ours = open(os.path.join(ROOT, 'build', 'xlat', 'rom.bin'), 'rb').read()
    prog = []
    for line in open(os.path.join(ROOT, 'build', 'xlat', 'program.txt')):
        a, size, kind, mod, text = line.rstrip('\n').split(' ', 4)
        prog.append((int(a, 16), int(size), kind, text))
    syms = sorted(int(l.split()[0], 16) for l in open(os.path.join(ROOT, 'build', 'xlat', 'symbols.txt'))
                  if l.split()[1][:1].isalpha() and int(l.split()[0], 16) >= 0xFF800000)
    syms = sorted(set(syms))
    insn_at = {a: (s, t) for a, s, k, t in prog if k == 'insn'}
    addrs = sorted(insn_at)
    good, bad = collections.Counter(), collections.Counter()
    bad_ex = {}
    found = 0
    import bisect
    for si, start in enumerate(syms):
        end = syms[si + 1] if si + 1 < len(syms) else start
        if start not in insn_at:
            continue
        k = bisect.bisect_left(addrs, start)
        run = []
        while k < len(addrs) and addrs[k] < end:
            run.append(addrs[k])
            k += 1
        if len(run) < 6:
            continue
        # a key of the first 4 instructions' first words
        off = lambda a: (a - 0xFF000000) >> 3  # noqa: E731
        key = b''.join(ours[off(a):off(a) + 2] for a in run[:4])
        # search: words consecutive only when instructions are 1 word; use the raw bytes of the first instruction run
        raw = ours[off(run[0]):off(run[min(5, len(run) - 1)])]
        pos = real.find(raw)
        if pos < 0 or real.find(raw, pos + 1) >= 0:
            continue
        found += 1
        base = 0xFF800000 + pos * 8 - run[0]
        for a in run:
            size, text = insn_at[a]
            m = text.split()[0]
            o = off(a)
            r = (a + base - 0xFF800000) >> 3
            if r + 2 > len(real):
                break
            if ours[o:o + 2] == real[r:r + 2]:
                good[m] += 1
            else:
                bad[m] += 1
                bad_ex.setdefault(m, (hex(a), text, ours[o:o + 2].hex(), real[r:r + 2].hex()))
                if '-v' in argv:
                    print(f'  differ at {a:08X} ({text}): function {start:08X}, real at {0xFF800000 + pos * 8:08X}')
                break  # the function differs from here on (or the encoding is wrong)
    print(f'{found} functions found in the real ROM')
    for m in sorted(set(good) | set(bad), key=lambda x: -(good[x] + bad[x])):
        print(f'  {m:8s} {good[m]:6d} same  {bad[m]:4d} differ' + (f'   e.g. {bad_ex[m]}' if m in bad_ex else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
