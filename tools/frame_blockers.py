"""Which labels keep frames from running natively only (from an engine --frame-report file).

    python frame_blockers.py FRAMES... [--state GAMSTATE] [--top N]

For each label the original ran: the frames it shows up in, and the frames where it is the only one (porting it
alone makes those frames native). GAMSTATE defaults to 4 (a match); several reports are summed.
"""
import collections
import sys


def main():
    args = sys.argv[1:]
    st = int(args[args.index("--state") + 1]) if "--state" in args else 4
    top = int(args[args.index("--top") + 1]) if "--top" in args else 40
    paths = [a for i, a in enumerate(args) if not a.startswith("--") and (i == 0 or not args[i - 1].startswith("--"))]
    seen, sole, insns = collections.Counter(), collections.Counter(), collections.Counter()
    total = bad = 0
    lines = [line for path in paths for line in open(path)]
    for line in lines:
        if line.startswith("#"):
            continue
        p = line.split()
        if len(p) < 6 or int(p[1]) != st:
            continue
        total += 1
        if p[5] == "-":
            continue
        bad += 1
        labels = [kv.rsplit("=", 1) for kv in p[5].split(";")]
        for name, n in labels:
            seen[name] += 1
            insns[name] += int(n)
        if len(labels) == 1:
            sole[labels[0][0]] += 1
    print(f"GAMSTATE {st}: {total} frames, {bad} not native only")
    print(f"{'sole':>5} {'seen':>5} {'insns':>8}  label")
    for name, _ in sorted(seen.items(), key=lambda kv: (-sole[kv[0]], -kv[1]))[:top]:
        print(f"{sole[name]:5} {seen[name]:5} {insns[name]:8}  {name}")


if __name__ == "__main__":
    sys.exit(main())
