"""Routines no session ever entered, and whether anything in the linked game refers to them.

    python dead_refs.py GEN_DIR ORIG_DIR COVER... [--cold FILE]

For every global routine (symbols.txt) of a linked module (gen/c/gsp_MODULE.c) none of whose instructions ran,
searches the linked modules' source (MODULE.ASM) for its name outside comments and outside its own label line.
No reference: a dead-code candidate (still check by hand: computed jumps and tables built at run time do not show).
Prints: candidates first, then the referenced ones with where.
"""
import bisect
import collections
import glob
import os
import re
import sys


def strip_comment(line):
    out, q = [], False
    for ch in line:
        if ch == '"':
            q = not q
        if ch == ';' and not q:
            break
        out.append(ch)
    s = ''.join(out)
    return '' if s.lstrip().startswith('*') and not s.startswith(' ') and not s.startswith('\t') else s


def main():
    args = sys.argv[1:]
    cold_file = args[args.index('--cold') + 1] if '--cold' in args else None
    pos = [a for i, a in enumerate(args) if not a.startswith('--') and (i == 0 or not args[i - 1].startswith('--'))]
    gen, orig, covers = pos[0], pos[1], pos[2:]
    hit = set()
    for p in covers:
        hit.update(int(l, 16) for l in open(p) if l.strip())
    syms = []
    for line in open(os.path.join(gen, 'symbols.txt')):
        f = line.split()
        if len(f) == 2 and re.fullmatch(r'[0-9A-F]{8}', f[0]) and '#' not in f[1] and '?' not in f[1] \
                and not f[1].startswith('__blk'):
            syms.append((int(f[0], 16), f[1]))
    syms.sort()
    addrs = [a for a, _ in syms]
    known = set()
    if cold_file:
        for line in open(cold_file, encoding='utf-8'):
            if line.strip() and not line.lstrip().startswith('#'):
                known.add(line.split('|')[1].strip())
    mods = [os.path.basename(p)[4:-2] for p in glob.glob(os.path.join(gen, 'c', 'gsp_*.c'))]
    routines = collections.defaultdict(lambda: [0, 0, ''])
    for mod in mods:
        t = open(os.path.join(gen, 'c', f'gsp_{mod}.c'), errors='replace').read()
        for a in (int(x, 16) for x in re.findall(r'GSP_TRACE_INSN\(c, 0x([0-9A-F]+)u\)', t)):
            i = bisect.bisect_right(addrs, a) - 1
            if i < 0:
                continue
            r = routines[syms[i][1]]
            r[0] += 1
            r[1] += a in hit
            r[2] = mod
    cold = {k: v for k, v in routines.items() if v[1] == 0 and k not in known and f'{v[2]}:*' not in known}
    src = {}
    for mod in mods:
        p = os.path.join(orig, mod + '.ASM')
        if os.path.exists(p):
            src[mod] = [strip_comment(l) for l in open(p, encoding='latin-1')]
    dead, used = [], []
    for name, (n, _, mod) in sorted(cold.items(), key=lambda kv: -kv[1][0]):
        pat = re.compile(r'(?<![\w#?])' + re.escape(name) + r'(?![\w])')
        refs = []
        for m, lines in src.items():
            for i, l in enumerate(lines):
                if not pat.search(l):
                    continue
                st = l.strip()
                if re.match(r'^(SUBRP?|\.def|\.ref|\.global|\.globl|\.GLOBAL|\.DEF|\.REF)\b', st, re.I) or \
                        re.match(r'^' + re.escape(name) + r'(:|\s|$)', l):
                    continue
                refs.append(f'{m}.ASM:{i + 1}: {st[:70]}')
        (used if refs else dead).append((name, n, mod, refs))
    print(f'never entered: {len(cold)} routines; no reference in the linked source: {len(dead)}')
    for name, n, mod, _ in dead:
        print(f'  DEAD? {n:5}  {mod:10} {name}')
    print('referenced:')
    for name, n, mod, refs in used:
        print(f'  {n:5}  {mod:10} {name}  <- {refs[0]}' + (f' (+{len(refs) - 1})' if len(refs) > 1 else ''))


if __name__ == '__main__':
    main()
