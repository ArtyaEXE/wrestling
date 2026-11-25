"""Compares the eight wrestler modules' copies of each mode handler (layout and instructions, names normalized).

    python modes_cmp.py GEN_C_DIR [MODE...]

For each mode_<x> label: per module the number of blocks / instructions, and whether the code is the same as BAM's
(block offsets from the label, instruction text with animation names, __blkN and macro label numbers removed).
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(__file__))
import strikes  # noqa: E402

MODES = ["mode_running", "mode_inair", "mode_attached", "mode_onground", "mode_bouncing", "mode_onturnbkl",
         "mode_block", "mode_dizzy", "mode_dead", "mode_oppoverhead", "mode_climbturnbkl", "mode_waitanim",
         "mode_grapple", "mode_master", "mode_slave", "mode_headhold", "mode_puppet2", "mode_headheld", "mode_puppet",
         "mode_inair2", "mode_chokehold", "mode_choking"]
NAMES = re.compile(r"\b(bam|hrt|dnk|lex|rzr|shn|und|ut|yok|brt)_\w+|W_[A-Z]+|__blk\d+|\?\d+")


def norm(t):
    return NAMES.sub("X", t.strip())


def body(by_addr, nxt, labels, mode):
    """Blocks of the handler: from its label to the next mode_ label (or 400 blocks)."""
    start = labels.get(mode)
    if start is None:
        return None
    stops = {a for l, a in labels.items() if l.startswith("mode_") and a != start}
    out, a = [], start
    while a is not None and a not in stops and len(out) < 400:
        b = by_addr[a]
        out.append((b.addr - start, b.n, tuple(norm(t) for _, t, _ in b.insns)))
        a = nxt.get(a)
    return out


def main():
    gen = sys.argv[1]
    modes = sys.argv[2:] or MODES
    mods = {m: strikes.parse(os.path.join(gen, f"gsp_{m}.c")) for m in strikes.MODULES}
    for mode in modes:
        bodies = {m: body(*mods[m], mode) for m in strikes.MODULES}
        ref = bodies["BAM"]
        cells = []
        for m, b in bodies.items():
            if b is None:
                cells.append(f"{m}:-")
                continue
            n = sum(x[1] for x in b)
            same = "?" if ref is None else "=" if b == ref else ("~" if [x[1:] for x in b] == [x[1:] for x in ref] else "x")
            cells.append(f"{m}:{n}{same}")
        print(f"{mode:18} " + " ".join(cells))


if __name__ == "__main__":
    sys.exit(main())
