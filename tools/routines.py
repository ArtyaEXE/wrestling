"""Which hot routines are leaves: candidates for native code, by call count.

    python routines.py GEN_C_DIR PROFILE [--modules WRESTLE,COLLIS,...] [--top N] [--leaves]

PROFILE is a wwf_engine --dispatch-profile file ("count addr label+0xOFF"); entries at offset 0 of a routine are its
calls through the dispatcher. For each such routine the generated C (gen/c/gsp_<MODULE>.c) gives its size and its
control flow out of itself: calls (calla/callr/call), and jumps to labels that are not its own (tail jumps such as
`jruc _next_command`, `jump a0`). A leaf has neither: native code can run it inline (native.h call_leaf).
"""
import glob
import os
import re
import sys

LABEL = re.compile(r"\s+/\* (\S+(?:, \S+)*) \*/\s*$")
INSN = re.compile(r"GSP_TRACE_INSN\(c, (0x[0-9A-F]+)u\);.*?/\* (.+?) \*/")
NATIVE = re.compile(r"GSP_NATIVE\(c, ")


def load_routines(gen_dir):
    routines = {}
    for path in glob.glob(os.path.join(gen_dir, "gsp_*.c")):
        module = os.path.basename(path)[4:-2]
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
        cur = None
        for line in lines:
            m = LABEL.match(line)
            if m:
                names = m.group(1).split(", ")
                name = next((n for n in names if not re.search(r"[#?]", n)), None)
                if name is None:
                    if cur:
                        cur["locals"].update(names)
                    continue
                cur = {"name": name, "module": module, "insns": [], "locals": set(names), "native": False}
                routines.setdefault(name, cur)
                continue
            if cur is None:
                continue
            if NATIVE.search(line) and not cur["insns"]:
                cur["native"] = True
            for im in INSN.finditer(line):
                cur["insns"].append(im.group(2))
    return routines


def outflow(r):
    out = []
    for text in r["insns"]:
        op, _, args = text.partition(" ")
        args = args.strip()
        if op in ("calla", "callr", "call"):
            out.append(f"{op} {args}")
        elif op in ("jump",):
            out.append(f"jump {args}")
        elif op.startswith("jr") or op.startswith("ja") or op in ("dsj", "dsjs", "dsjeq", "dsjne"):
            target = args.split(",")[-1].strip()
            if target and target not in r["locals"] and not re.match(r"^[-+0-9]", target):
                out.append(f"{op} {target}")
    return out


def main():
    gen_dir, prof = sys.argv[1], sys.argv[2]
    mods, top, leaves_only = None, 60, False
    args = sys.argv[3:]
    while args:
        a = args.pop(0)
        if a == "--modules":
            mods = set(args.pop(0).split(","))
        elif a == "--top":
            top = int(args.pop(0))
        elif a == "--leaves":
            leaves_only = True
    routines = load_routines(gen_dir)
    shown = 0
    for line in open(prof):
        parts = line.split()
        if len(parts) < 3 or not parts[2].endswith("+0x0"):
            continue
        name = parts[2][:-4]
        r = routines.get(name)
        if not r or (mods and r["module"] not in mods):
            continue
        out = outflow(r)
        if leaves_only and out:
            continue
        tag = "native" if r["native"] else ("LEAF" if not out else f"{len(out)} out")
        callees = sorted(set(o.split(" ", 1)[1] for o in out))
        print(f"{int(parts[0]):10d} {r['module']:10s} {name:28s} {len(r['insns']):4d} insns  {tag:8s} {' '.join(callees)[:90]}")
        shown += 1
        if shown >= top:
            break


if __name__ == "__main__":
    sys.exit(main())
