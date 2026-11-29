"""Every wrestler's move inputs, as button sequences for the engine's combo monkey (wwf_engine --combos).

    python combos.py ORIG_DIR GEN_C_DIR OUT.txt

Sources:
  - the secret move tables (`xxx_secret_moves` in each wrestler module): a "button hold test" routine first, then
    tables of (value, mask) words, NEWEST input first, ended by 8000h|max ticks - check_secret_moves (WRESTLE.ASM)
    matches them against the queue of fresh inputs. Written out oldest first.
  - the WAITSWITCH_DWN watchers in the compiled original: consecutive
    instances of one module sharing their FAIL address are the steps of one combo, in order.
  - holds: the button hold tests charge with a super button held (get_powerp_dtime >= 100): super punch / super
    kick held 120 frames, then released.

Output: "[MODULE]" sections, one combo per line, steps separated by spaces; a step is stick and button names joined
with '+': U D A T (up, down, away, toward - relative to the opponent), P B SP K SK; "hold:SP:120" holds SP.
"""
import collections
import os
import re
import sys
from pathlib import Path

WRESTLERS = {'BAM': 'BAM.ASM', 'BRET': 'BRET.ASM', 'DOINK': 'DOINK.ASM', 'LEX': 'LEX.ASM', 'RAZOR': 'RAZOR.ASM',
             'SHAWN': 'SHAWN.ASM', 'TAKER': 'TAKER.ASM', 'YOKO': 'YOKO.ASM'}
SYM = {'J_UP': 1, 'J_DOWN': 2, 'J_AWAY': 4, 'J_TOWARD': 8, 'J_UP_AWAY': 5, 'J_DOWN_AWAY': 6, 'J_UP_TOWARD': 9,
       'J_DOWN_TOWARD': 10, 'J_LEFT': 0x400, 'J_RIGHT': 0x800, 'J_REAL_LR': 0xC00, 'J_ALL': 0xC0F,
       'J_FLIPPED_LR': 12, 'B_PUNCH': 0x10, 'B_BLOCK': 0x20, 'B_SPUNCH': 0x40, 'B_KICK': 0x80, 'B_SKICK': 0x100}


def ev(expr):
    v = 0
    for t in re.split(r'\s*\|\s*', expr.strip()):
        t = t.strip()
        if t in SYM:
            v |= SYM[t]
        elif re.fullmatch(r'[0-9A-Fa-f]+h', t):
            v |= int(t[:-1], 16)
        elif re.fullmatch(r'\d+', t):
            v |= int(t)
        else:
            raise ValueError(t)
    return v


def step_name(v):
    parts = []
    for bit, n in ((1, 'U'), (2, 'D'), (4, 'A'), (8, 'T')):
        if v & bit:
            parts.append(n)
    for bit, n in ((0x10, 'P'), (0x20, 'B'), (0x40, 'SP'), (0x80, 'K'), (0x100, 'SK')):
        if v & bit:
            parts.append(n)
    return '+'.join(parts)


def secret_tables(path):
    lines = open(path, encoding='latin-1').read().split('\n')
    clean = [l.split(';')[0].rstrip() for l in lines]
    labels = {}
    for i, l in enumerate(clean):
        m = re.match(r'^(#?\w+)\s*$', l)
        if m:
            labels[m.group(1)] = i
    start = next(i for i, l in enumerate(clean) if re.match(r'^\w+_secret_moves\s*$', l))
    names = []
    for l in clean[start + 1:]:
        m = re.match(r'^\s+\.long\s+(\S+)', l)
        if not m:
            continue
        if m.group(1) == '0':
            break
        names.append(m.group(1))
    combos = []
    for name in names[1:]:                                       # names[0]: the button hold test
        i = labels[name] + 1
        words = []
        while True:
            m = re.match(r'^\s+\.word\s+(.*)$', clean[i])
            i += 1
            if not m:
                if clean[i - 1].strip() == '':
                    continue
                break
            vals = [x.strip() for x in m.group(1).split(',')]
            if len(vals) == 1:                                   # 8000h|max
                break
            words.append(ev(vals[0]))
        combos.append([step_name(v) for v in reversed(words)])
    return combos


# Read the expanded WAITSWITCH_DWN macro in the original program. Its three
# failure branches share the process's retry label, which groups its steps.
SWITCH_STEP = re.compile(
    r'^movk 1,a0\ncalla PRCSLP\ndec a11\njrz (?P<retry>[^\n]+)\n'
    r'move \*a8\(SPECIAL_MOVE_ADDR\),a0,L\njrnz (?P=retry)\n'
    r'move \*a8\(BUT_VAL_DOWN\),a0\nsll 4,a0\nmove \*a8\(STICK_REL_NEW\),a1\n'
    r'or a1,a0\nandni [^\n]+,a0\njrz [^\n]+\ncmpi (?P<buttons>[^,\n]+),a0\njrne (?P=retry)$',
    re.MULTILINE)


def watcher_combos(gen):
    groups = collections.OrderedDict()
    source = Path(gen)
    root = Path(__file__).resolve().parents[1]
    # Older build commands pass the path where the partial runtime table lived.
    if source.resolve() == root / 'engine/src/native/watchers_tables.inc':
        source = root / 'build/engine/xlat'
    if source.is_file():
        # Support full tables previously exported by this toolchain.
        pattern = r'\{(?:0x[0-9A-F]+u, ){6}0x([0-9A-F]+)u, 0x[0-9A-F]+u, 0x([0-9A-F]+)u, "(\w+)"\}'
        for fail, value, mod in re.findall(pattern, source.read_text()):
            groups.setdefault((mod, fail), []).append(int(value, 16))
    else:
        for mod in WRESTLERS:
            text = (source / f'gsp_{mod}.c').read_text(encoding='utf-8')
            asm = '\n'.join(re.findall(r'GSP_TRACE_INSN[^\n]*?/\* (.*?) \*/', text))
            for match in SWITCH_STEP.finditer(asm):
                groups.setdefault((mod, match['retry']), []).append(ev(match['buttons']))
    return group_steps(groups)


def group_steps(groups):
    out = collections.defaultdict(list)
    for (mod, _), sws in groups.items():
        out[mod].append([step_name(v) for v in sws])
    return out


def main():
    orig, gen, out = sys.argv[1:4]
    watch = watcher_combos(gen)
    with open(out, 'w') as f:
        f.write('# Generated by tools/combos.py - do not edit. Every wrestler\'s move inputs (see the script).\n')
        for mod, asm in WRESTLERS.items():
            combos = secret_tables(os.path.join(orig, asm)) + watch.get(mod, [])
            combos += [['hold:SP:120'], ['hold:SK:120']]
            seen, uniq = set(), []
            for c in combos:
                k = ' '.join(c)
                if c and all(c) and k not in seen:
                    seen.add(k)
                    uniq.append(k)
            f.write(f'[{mod}]\n' + ''.join(u + '\n' for u in uniq))
            print(mod, len(uniq))


if __name__ == '__main__':
    main()
