"""The kinds of blits all test sessions drew (wwf_engine --blit-report files, from runs with --video-crosscheck).

    python blit_features.py [--absent FILE] REPORT...

Every rule of the engine's blitter (src/video/blitter.cpp) has a feature name; a rule no session exercised was never
checked against the core's blitter. Fails (exit 1) if a required feature has no blit, unless the absent file names it
with the reason the game never draws that kind of blit ("name | reason" lines, # comments).
"""
import sys
from collections import defaultdict

REQUIRED = [
    "page_0", "page_1", "write_zero", "write_nonzero", "const_zero", "const_nonzero", "flip_h", "flip_v",
    "scale_x_shrink", "scale_x_grow", "scale_y_shrink", "scale_y_grow", "flip_h_scaled", "flip_v_scaled",
    "part_x", "part_y", "clipped_x", "clipped_y", "nothing_drawn",
    "skip_start", "skip_end",  # counted by the engine's DMA (native runs): DMAOFFST's row skips
]


def main(argv):
    absent = {}
    files = []
    i = 0
    while i < len(argv):
        if argv[i] == "--absent":
            for line in open(argv[i + 1], encoding="utf-8"):
                if line.lstrip().startswith("#") or "|" not in line:
                    continue
                name, reason = line.split("|", 1)
                absent[name.strip()] = reason.strip()
            i += 2
            continue
        files.append(argv[i])
        i += 1
    total = defaultdict(int)
    where = defaultdict(set)
    for path in files:
        scn = path.replace("\\", "/").rsplit("/", 1)[-1].rsplit(".", 1)[0]
        for line in open(path, encoding="utf-8"):
            parts = line.split()
            if len(parts) == 2:
                total[parts[0]] += int(parts[1])
                if int(parts[1]):
                    where[parts[0]].add(scn)
    bad = 0
    for name in REQUIRED + sorted(k for k in total if k not in REQUIRED):
        n = total.get(name, 0)
        note = ""
        if n == 0 and name in absent:
            note = "  (never: " + absent[name] + ")"
        elif n == 0:
            note = "  <- NOT CHECKED"
            bad += 1
        elif name in absent:
            note = "  (listed as never drawn, but drawn: fix the absent file)"
            bad += 1
        print(f"  {name:20s} {n:12d}  {len(where[name]):3d} sessions{note}")
    print(f"{len(files)} sessions, {bad} problems")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
