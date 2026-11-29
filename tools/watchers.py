"""The WAITSWITCH_DWN instances of the wrestler modules (the special moves' input watchers), as a table for the native
interpreter (engine/src/native/watchers.cpp).

    python watchers.py GEN_C_DIR OUT.inc

The macro (MACROS.H) always expands to the same five blocks:
  A  movk 1,a0 / calla PRCSLP                                       (SLEEPK 1)
  B  dec a11 / jrz FAIL                                             (the timeout)
  C  move *a8(SPECIAL_MOVE_ADDR),a0,L / jrnz FAIL                   (a special move already on)
  D  move *a8(BUT_VAL_DOWN),a0 / sll 4,a0 / move *a8(STICK_REL_NEW),a1 / or a1,a0 / andni MASK,a0 / jrz A
  E  cmpi SWITCHES,a0 / jrne FAIL                                   (then on at NEXT)
Each instance found in the generated C (gen/c/gsp_MODULE.c) gives A..E, NEXT, FAIL, the AND value and SWITCHES.
"""
import glob
import os
import re
import sys

CASE = re.compile(r"case 0x([0-9A-F]+)u: L_[0-9A-F]+: (?:GSP_NATIVE\(c, 0x[0-9A-F]+u\); )?GSP_ENTER\(c, 0x[0-9A-F]+u, (\d+)\);")
INSN = re.compile(r"GSP_TRACE_INSN\(c, 0x[0-9A-F]+u\); (.*?)\s*/\* (.+?) \*/\s*$")
MODULES = ["BAM", "BRET", "DNK", "DOINK", "LEX", "RAZOR", "SHAWN", "TAKER", "YOKO"]


def blocks(path, ported_gates=None):
    out = []
    gate_offset = None
    for line in open(path, encoding="utf-8", errors="replace"):
        if re.fullmatch(r"\s*/\* \w+_hdhold_combo[12] \*/\s*", line):
            gate_offset = 1  # Headhold watchers retry the mode check after the sleep.
        elif re.fullmatch(r"\s*/\* (?!dnk_hdhold_buzz )\w+_hdhold_\w+ \*/\s*", line):
            gate_offset = 1
        elif re.fullmatch(r"\s*/\* \w+_grab_toss_air \*/\s*", line):
            gate_offset = 1  # Toss watchers rearm directly after their entry sleep.
        elif line.strip() in ("/* rzr_sliding_rug */", "/* shn_sliding_kicktoss */",):
            gate_offset = 1
        elif line.strip() in ("/* und_spirit_push */", "/* und_spirit_pull */",):
            gate_offset = 1
        elif line.strip() in ("/* dnk_hdhold_buzz */", "/* yok_salt_throw */",):
            gate_offset = 1
        elif line.strip() in ("/* std_walk_fast */", "/* __blk267#tag */",):
            gate_offset = 1
        elif line.strip() in ("/* std_taunt */",):
            gate_offset = 2
        elif line.strip() in ("/* shn_swirl_speedkick */",):
            gate_offset = 1
        elif line.strip() in ("/* shn_flipslam */",):
            gate_offset = 1
        elif line.strip() in ("/* und_choke_slide */",):
            gate_offset = 1
        elif line.strip() in ("/* und_finish_move1 */",):
            gate_offset = 1
        elif line.strip() == "/* hrt_roll_uppercut */":
            gate_offset = 0  # Bret retries from the initial sleep itself.
        m = CASE.search(line)
        if m:
            if gate_offset is not None and ported_gates is not None:
                ported_gates.add(len(out) + gate_offset)
            gate_offset = None
            out.append([int(m.group(1), 16), int(m.group(2)), []])
            continue
        m = INSN.search(line)
        if m and out:
            out[-1][2].append((m.group(2).strip(), m.group(1)))
    return out


def asm(b):
    return [i[0] for i in b[2]]


def goto(code):
    m = re.search(r"goto L_([0-9A-F]+);", code)
    return int(m.group(1), 16) if m else None


def match(bs, k):
    if k + 5 >= len(bs):
        return None
    a, b, c, d, e = bs[k:k + 5]
    if asm(a) != ["movk 1,a0", "calla PRCSLP"]:
        return None
    if len(asm(b)) != 2 or asm(b)[0] != "dec a11" or not asm(b)[1].startswith("jrz "):
        return None
    if len(asm(c)) != 2 or asm(c)[0] != "move *a8(SPECIAL_MOVE_ADDR),a0,L" or not asm(c)[1].startswith("jrnz "):
        return None
    ad = asm(d)
    if (len(ad) != 6 or ad[0] != "move *a8(BUT_VAL_DOWN),a0" or ad[1] != "sll 4,a0"
            or ad[2] != "move *a8(STICK_REL_NEW),a1" or ad[3] != "or a1,a0" or not ad[4].startswith("andni ")
            or not ad[5].startswith("jrz ")):
        return None
    ae = asm(e)
    if len(ae) != 2 or not ae[0].startswith("cmpi ") or not ae[1].startswith("jrne "):
        return None
    # the return address of the PRCSLP call is B
    if f"gsp_push(c, 0x{b[0]:08X}u)" not in a[2][1][1]:
        return None
    fail = goto(b[2][1][1])
    if goto(c[2][1][1]) != fail or goto(e[2][1][1]) != fail or goto(d[2][5][1]) != a[0]:
        return None
    andv = int(re.search(r"c->r\[0\] &= 0x([0-9A-F]+)u;", d[2][4][1]).group(1), 16)
    sw = int(re.search(r"gsp_sub\(c, c->r\[0\], 0x([0-9A-F]+)u, 0\)", e[2][0][1]).group(1), 16)
    nxt = bs[k + 5][0]
    return (a[0], b[0], c[0], d[0], e[0], nxt, fail, andv, sw)


def prefix(bs, k):
    """The block before instance k's A, if it only sets a11 (clr a11 / movi K,a11) and falls into A: (addr, value)."""
    if k == 0:
        return None
    p = bs[k - 1]
    ap = asm(p)
    if ap == ["clr a11"]:
        return (p[0], 0, 1)
    if len(ap) == 1 and ap[0].startswith("movi ") and ap[0].endswith(",a11"):
        m = re.search(r"c->r\[11\] = 0x([0-9A-F]+)u;", p[2][0][1])
        return (p[0], int(m.group(1), 16), 0) if m else None
    return None


def main():
    gen, out = sys.argv[1], sys.argv[2]
    rows = []
    pres = []
    for mod in MODULES:
        path = os.path.join(gen, f"gsp_{mod}.c")
        if not os.path.exists(path):
            continue
        gate_indices = set()
        bs = blocks(path, gate_indices)
        ported = {bs[i][0] for i in gate_indices}
        n = 0
        for k in range(len(bs)):
            r = match(bs, k)
            if r and r[6] not in ported:
                pre = prefix(bs, k)
                if pre:
                    pres.append((pre, len(rows)))
                rows.append((mod, r))
                n += 1
        print(f"{mod}: {n} WAITSWITCH_DWN")
    with open(out, "w", newline="\n") as f:
        f.write("// Generated by tools/watchers.py from gen/c - do not edit.\n")
        f.write("// {A, B, C, D, E, NEXT, FAIL, AND, SWITCHES, module}: see watchers.cpp\n")
        f.write("const WaitSwitch wait_switches[] = {\n")
        for mod, r in rows:
            f.write("    {" + ", ".join(f"0x{v:08X}u" for v in r) + f', "{mod}"}},\n')
        f.write("};\n")
        f.write("// {the block before A that sets a11 and falls into A, the a11 value, 1: clr (else movi), instance}\n")
        f.write("const WsPrefix ws_prefixes[] = {\n")
        for (addr, val, clr), i in pres:
            f.write(f"    {{0x{addr:08X}u, 0x{val:08X}u, {clr}, {i}}},\n")
        f.write("};\n")
    print(f"{len(rows)} instances, {len(pres)} a11 prefixes -> {out}")


if __name__ == "__main__":
    main()
