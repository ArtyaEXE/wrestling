"""Rewrites the generated sections at the end of engine/native/natives.txt from the generated tables
(moveprog_tables.inc, holds_tables.inc): every entry and continuation those native files register.

    python natives_gen.py
"""
import os
import re

ROOT = os.path.join(os.path.dirname(__file__), "..")
NAT = os.path.join(ROOT, "engine", "native", "natives.txt")
SRC = os.path.join(ROOT, "engine", "src", "native")
HEAD = "# move programs and mode_running chains"


def moveprog_lines():
    inc = open(os.path.join(SRC, "moveprog_tables.inc")).read()
    out = []
    for m in re.finditer(r'\{0x([0-9A-F]{8})u, \d+, \d+, "([^"]+)"\}', inc):
        out.append(f"0x{m.group(1)}   # prog {m.group(2)}")
    for m in re.finditer(r"^const Chain (\w+)_chains\[\] = \{\n((?:    \{.*\n)*)", inc, re.M):
        for a in re.findall(r"^    \{0x([0-9A-F]{8})u", m.group(2), re.M):
            out.append(f"0x{a}   # {m.group(1)} mode_running chain")
    for m in re.finditer(r"^const Step (\w+)_steps\[\] = \{\n((?:    \{.*\n)*)", inc, re.M):
        seen = set()
        for a in re.findall(r"\{S_CALLO, \{0x[0-9A-F]+u, 0x([0-9A-F]+)u\}\}", m.group(2)):
            if a not in seen:
                seen.add(a)
                out.append(f"0x{int(a, 16):08X}   # {m.group(1)} move program: return of a call of the original")
    return out


def holds_lines():
    inc = open(os.path.join(SRC, "holds_tables.inc")).read()
    out = ["bozo_check", "0xFFA369E0   # bozo_check: return of calla FIND_AND_KILL_ENDLESS (native continuation)"]
    for e in re.finditer(r'    \{"(\w+)", (.*?)\n(?=    \{"|\};)', inc, re.S):
        mod = e.group(1)
        # one table row per line: headheld, onturnbkl, headhold, oppoverhead, choke (an all-zero row: none). Every
        # row is kept (a regex for rows with addresses skipped the zero rows and shifted the later ones).
        rows = e.group(0).rstrip("\n").split("\n")
        assert len(rows) == 5, (mod, len(rows))
        vals = [[int(v, 16) for v in re.findall(r"0x([0-9A-F]{8})u", r)] for r in rows]
        hh, otb, hk = vals[0], vals[1], vals[2]
        out.append(f"0x{hh[0]:08X}   # {mod} mode_headheld")
        out.append(f"0x{hh[3]:08X}   # {mod} mode_headheld: return of calla bozo_check")
        out.append(f"0x{otb[0]:08X}   # {mod} mode_onturnbkl")
        out.append(f"0x{hk[0]:08X}   # {mod} mode_headhold")
        # HeadholdW: base, taker, t_anim, t_frame_blk, t_frame_ptr, t_chokehold, t_rets, bozo_blk, bozo_ret, ...
        hkrow = re.search(r"\{(0x[0-9A-F]{8})u, (true|false), (?:0x[0-9A-F]{8}u|0), (?:0x[0-9A-F]{8}u|0), "
                          r"(?:0x[0-9A-F]{8}u|0), (?:0x[0-9A-F]{8}u|0), (?:0x[0-9A-F]{8}u|0), 0x([0-9A-F]{8})u, "
                          r"0x([0-9A-F]{8})u", e.group(0))
        out.append(f"0x{hkrow.group(4)}   # {mod} mode_headhold: return of calla bozo_check")
        if vals[3]:
            b = vals[3][0]
            out.append(f"0x{b:08X}   # {mod} mode_oppoverhead")
            out.append(f"0x{b + 0x100:08X}   # {mod} mode_oppoverhead: return of calla FIND_AND_KILL_ENDLESS")
            out.append(f"0x{b + 0x380:08X}   # {mod} mode_oppoverhead: return of calla execute_walk")
        if vals[4]:
            out.append(f"0x{vals[4][0]:08X}   # {mod} mode_chokehold")
            out.append(f"0x{vals[4][3]:08X}   # {mod} mode_choking")
    return out


def watchers_lines():
    inc = open(os.path.join(SRC, "watchers_tables.inc")).read()
    out = []
    for m in re.finditer(r"\{0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, "
                         r"0x([0-9A-F]{8})u, [^\n]*\"(\w+)\"\}", inc):
        for part, a in zip("ABCDE", m.groups()[:5]):
            out.append(f"0x{a}   # {m.group(6)} WAITSWITCH_DWN {part}")
    pre = inc[inc.index("const WsPrefix"):]
    for a in re.findall(r"\{0x([0-9A-F]{8})u, 0x[0-9A-F]{8}u, \d, \d+\}", pre):
        out.append(f"0x{a}   # WAITSWITCH_DWN: the a11 setup before it")
    return out


def modewait_lines():
    inc = open(os.path.join(SRC, "modewait_tables.inc")).read()
    out = []
    for m in re.finditer(r'\{0x([0-9A-F]{8})u, 0x[0-9A-F]{8}u, 0x[0-9A-F]{8}u, \d+, \d+, "(\w+)", \d+\}', inc):
        out.append(f"0x{m.group(1)}   # {m.group(2)} mode wait: SLEEPK 1")
    blk = inc[inc.index("const MwBlock"):inc.index("const ModeWait")]
    for a in re.findall(r"\{0x([0-9A-F]{8})u, \d+, \d+, \d+\}", blk):
        out.append(f"0x{a}   # mode wait: a chain block")
    return out


def secret_actions_lines():
    inc = open(os.path.join(SRC, "secret_actions_tables.inc")).read()
    out = []
    for m in re.finditer(r'\{0x([0-9A-F]{8})u, 0x[0-9A-F]+u, \d+, 0x[0-9A-F]{8}u, 0x[0-9A-F]{8}u, 0x([0-9A-F]{8})u, '
                         r'.*"(\w+ [^"]+)"\},', inc):
        out.append(f"0x{m.group(1)}   # {m.group(3)}: secret action opening")
        out.append(f"0x{m.group(2)}   # {m.group(3)}: secret action, return of get_opp_plyrmode")
    return out


def pupwait_lines():
    inc = open(os.path.join(SRC, "pupwait_tables.inc")).read()
    out = []
    for m in re.finditer(r"\{" + r", ".join([r"0x([0-9A-F]{8})u"] * 6) + r", [^\n]*// (\w+)", inc):
        for part, a in zip("ABCDEF", m.groups()[:6]):
            out.append(f"0x{a}   # PUPWAITSWITCH {m.group(7)} {part}")
    return out


def charge_lines(existing):
    inc = open(os.path.join(SRC, "charge_tables.inc")).read()
    out = []
    for m in re.finditer(r"\{" + r", ".join([r"0x([0-9A-F]{8})u"] * 6) + r", [^\n]*\"(\w+ [^\"]+)\"\}", inc):
        for part, a in zip(["#start_over", "#loop1", "wake", "jruc", "#p1"], m.groups()[:5]):
            if int(a, 16) not in existing:
                out.append(f"0x{a}   # {m.group(7)}: charge process {part}")
    return out


def rets_blocks_lines(existing):
    inc = open(os.path.join(SRC, "rets_blocks_tables.inc")).read()
    out = []
    for a, note in re.findall(r"0x([0-9A-F]{8})u,  // ([^\n]+)", inc):
        if int(a, 16) not in existing:
            out.append(f"0x{a}   # rets block: {note}")
    return out


def main():
    t = open(NAT).read()
    t = t[:t.index(HEAD)].rstrip("\n") + "\n"
    t += ("\n" + HEAD + " (src/native/moveprog.cpp, tables from tools/moveprog.py)\n" + "\n".join(moveprog_lines()) +
          "\n\n# holds.cpp: mode_headheld, mode_onturnbkl, mode_headhold, mode_oppoverhead, bozo_check "
          "(tables from tools/holds.py)\n" + "\n".join(holds_lines()) + "\n" +
          "\n# watchers.cpp: WAITSWITCH_DWN instances (tables from tools/watchers.py)\n" +
          "\n".join(watchers_lines()) + "\n" +
          "\n# watchers.cpp: mode wait loops (tables from tools/modewait.py)\n" + "\n".join(modewait_lines()) + "\n" +
          "\n# secret_actions.cpp: the opening of secret move actions (tables from tools/secret_actions.py)\n" +
          "\n".join(secret_actions_lines()) + "\n" +
          "\n# watchers.cpp: PUPWAITSWITCH instances (tables from tools/pupwait.py)\n" +
          "\n".join(pupwait_lines()) + "\n")
    # the generic rets entries only where nothing else is listed (rets_blocks.cpp registers last and skips those)
    existing = set()
    for line in t.splitlines():
        m = re.match(r"0x([0-9A-Fa-f]{8})", line)
        if m:
            existing.add(int(m.group(1), 16))
    chg = charge_lines(existing)
    t += "\n# watchers.cpp: charge processes (tables from tools/charge.py)\n" + "\n".join(chg) + "\n"
    for line in chg:
        existing.add(int(line[2:10], 16))
    sleeps = []
    for a, note in re.findall(r"\{0x([0-9A-F]{8})u, \d, \d+, 0x[0-9A-F]{8}u\},  // (\w+)",
                              open(os.path.join(SRC, "sleep_blocks_tables.inc")).read()):
        if int(a, 16) not in existing:
            sleeps.append(f"0x{a}   # sleep block: {note}")
            existing.add(int(a, 16))
    t += "\n# rets_blocks.cpp: SLEEPK blocks waking native code (tables from tools/sleep_blocks.py)\n" + "\n".join(sleeps) + "\n"
    t += ("\n# rets_blocks.cpp: rets right after a call (tables from tools/rets_blocks.py)\n" +
          "\n".join(rets_blocks_lines(existing)) + "\n")
    open(NAT, "w", newline="\n").write(t)
    print("natives.txt: generated sections rewritten")


if __name__ == "__main__":
    main()
