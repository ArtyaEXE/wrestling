"""Compact listing of a routine's blocks from the generated C (gen/c/gsp_<MODULE>.c), for writing native code.

    python blocks.py [--raw] GEN_C_FILE LABEL [LABEL...]   (--raw: the generated C itself, trace calls dropped)

For each routine (the `/* LABEL */` comment in the generated file) prints, up to the next routine, every block as
`== ADDR n=N` followed by the original instructions (`ADDR  asm`). Calls (`calla X`) are marked with their return
address (the next instruction), which a native continuation would be registered on.
"""
import re
import sys


def main():
    raw = "--raw" in sys.argv
    args = [a for a in sys.argv[1:] if a != "--raw"]
    path, labels = args[0], args[1:]
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    starts = [i for i, l in enumerate(lines) if re.match(r"\s+/\* (\S+) \*/\s*$", l)]
    for label in labels:
        idx = [i for i in starts if lines[i].strip() == f"/* {label} */"]
        if not idx:
            print(f"{label}: not found")
            continue
        i = idx[0]
        nxt = next((s for s in starts if s > i and not re.search(r"[#?]", lines[s])), len(lines))
        print(f"######## {label}")
        if raw:
            for l in lines[i + 1:nxt]:
                print(re.sub(r"GSP_TRACE_INSN\(c, 0x[0-9A-F]+u\); ", "", l).replace("GSP_NZ(c, t); c->v = 0; ", "NZ0 "))
            continue
        insns = []
        for l in lines[i + 1:nxt]:
            lab = re.match(r"\s+/\* (\S+) \*/\s*$", l)
            if lab:
                insns.append(("label", lab.group(1), ""))
            b = re.search(r"case (0x[0-9A-F]+)u: L_\w+: (?:GSP_NATIVE\(c, 0x[0-9A-F]+u\); )?GSP_ENTER\(c, 0x[0-9A-F]+u, (\d+)\)", l)
            if b:
                insns.append(("blk", b.group(1), b.group(2)))
            for m in re.finditer(r"GSP_TRACE_INSN\(c, (0x[0-9A-F]+)u\);.*?/\* (.+?) \*/", l):
                insns.append(("insn", m.group(1), m.group(2)))
        for k, (kind, addr, text) in enumerate(insns):
            if kind == "label":
                print(f"{addr}:")
                continue
            if kind == "blk":
                print(f"== {addr} n={text}")
                continue
            note = ""
            if text.startswith("calla") or text.startswith("call "):
                ret = next((a for kk, a, _ in insns[k + 1:] if kk == "insn"), "?")
                note = f"    ; ret {ret}"
            print(f"   {addr}  {text}{note}")


if __name__ == "__main__":
    sys.exit(main())
