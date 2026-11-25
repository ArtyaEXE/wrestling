"""Instructions the original still runs, by routine (not by label), from wwf_engine --dispatch-profile files.

    python nonnative_by_routine.py GEN_C_DIR PROFILE [BASE_PROFILE] [--top N]

With BASE_PROFILE, its counts are subtracted (e.g. a run to the select screen from a run into the match: what the
match frames alone run). A routine is the last label without '#' / '?' at or before an address in gen/c.
"""
import bisect
import glob
import os
import re
import sys
from collections import Counter

CASE = re.compile(r"case 0x([0-9A-F]+)u:")
LABEL = re.compile(r"^\s*/\* (\S+(?:, \S+)*) \*/\s*$")
PROF = re.compile(r"\s*\d+ ([0-9A-F]+) \S+ insns (\d+) native (\d+)")


def routine_index(gen_dir):
    starts = []
    for path in glob.glob(os.path.join(gen_dir, "gsp_*.c")):
        module = os.path.basename(path)[4:-2]
        pending = None
        for line in open(path, encoding="utf-8", errors="replace"):
            m = LABEL.match(line)
            if m:
                names = [n for n in m.group(1).split(", ") if not re.search(r"[#?]", n)]
                if names:
                    pending = names[0]
                continue
            m = CASE.search(line)
            if m and pending:
                starts.append((int(m.group(1), 16), f"{module}:{pending}"))
                pending = None
    starts.sort()
    return [a for a, _ in starts], [n for _, n in starts]


def load(path, addrs, names):
    out = Counter()
    for line in open(path):
        m = PROF.match(line)
        if not m:
            continue
        a = int(m.group(1), 16)
        i = bisect.bisect_right(addrs, a) - 1
        out[names[i] if i >= 0 else "?"] += int(m.group(2)) - int(m.group(3))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    top = 40
    if "--top" in sys.argv:
        top = int(sys.argv[sys.argv.index("--top") + 1])
        args.remove(str(top))
    addrs, names = routine_index(args[0])
    cur = load(args[1], addrs, names)
    if len(args) > 2:
        cur.subtract(load(args[2], addrs, names))
    cur = Counter({k: v for k, v in cur.items() if v > 0})
    print(f"not native: {sum(cur.values())} instructions in {len(cur)} routines")
    for k, v in cur.most_common(top):
        print(f"{v:12d}  {k}")


if __name__ == "__main__":
    main()
