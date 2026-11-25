"""Move programs: the wrestler modules' move code (outside mode_normal's strikes) as sequences of named steps, for the
native step runner (src/native/moveprog.cpp).

    python moveprog.py GEN_C_DIR [--emit OUT.inc] [-v]

A program starts at a label (a button handler's target) and is read block by block as steps:
  IGNORE (calla ck_ignore / jrc), FACING (FACING_DIR & NEW_FACING_DIR & L|R, jrz), OPPMODE (calla get_opp_plyrmode),
  MODE_EQ (cmpi MODE_x,a0 / jreq), SETMODE (PUSH a0, unless dead PLYRMODE = m, PULL a0), CLR_RUN (RUN_TIME = 0),
  ANIM (movi / calla change_anim1[a]), ANIM24 (FACE24 then change_anim1a), SOUND (one WRSND sound), HALVE (OBJ_XVEL / 2),
  XDIST_LT (CLOSEST_XDIST < k: jrlt), CLINE (BAM / DOINK running clothesline checks), RETS, GOTO (jruc),
  CALLN (calla of a native leaf), CALLO (calla of a routine still the original's: the program goes on natively at
  the return address), FIELDBIT (a word field of a13 into a0, btst, jrz / jrnz), BITJ (btst of a0 again, jrz / jrnz), SET_A0 (movi
  alone: its call is in the next block), CLR_FIELD (clr a0, a0 into a field of a13), SET_FIELD (movi k,a0, a0 into
  a field of a13), VICTIM_MODE (WHOIHIT's PLYRMODE = m, a bit of his ANIMODE cleared), STICKFACE (stick == NEW_FACING_DIR & 0Ch, jrz /
  jrnz), FIELDZ (a word field of a13 into a0, jrz / jrnz), SPDMG (SPECIAL_DAMAGE_TIME = PCNT + k, NEXT_DAMAGE = d).
Block starts the steps do not own become BLK steps (charge the block). Exits (jumps out of the program) go to other
programs or, if a target does not parse, to the original. Anything else in the code: the program does not parse
(stays the original's).

Also the JJXM chains of mode_running's button handlers (strikes.parse_chain), whose targets are programs, and the
button handlers of mode_onturnbkl (holds.py).
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(__file__))
import strikes  # noqa: E402
import running  # noqa: E402
import holds  # noqa: E402

S = {k: i for i, k in enumerate(["BLK", "RETS", "GOTO", "IGNORE", "FACING", "OPPMODE", "MODE_EQ", "SETMODE", "CLR_RUN",
                                   "ANIM", "ANIM24", "SOUND", "HALVE", "XDIST_LT", "CLINE", "CALLO", "CALLN",
                                   "FIELDBIT", "STICKFACE", "FIELDZ", "SPDMG", "BITJ", "SET_A0",
                                   "CLR_FIELD", "SET_FIELD", "VICTIM_MODE"])}
# native leaves a CALLN step calls (index = the step's value)
LEAVES = ["change_anim1a", "change_anim1", "change_anim2", "change_anim2a", "ck_ignore", "get_opp_plyrmode"]
# calls that steps own (never CALLO)
OWNED = {"table_sound"}
FIELD = re.compile(r"c->r\[13\] \+ 0x([0-9A-F]+)u")
ABS = re.compile(r"gsp_ld\(c, 0x([0-9A-F]+)u")
MODES = {"MODE_NORMAL": 0, "MODE_RUNNING": 1, "MODE_INAIR": 2, "MODE_ATTACHED": 3, "MODE_ONGROUND": 4,
         "MODE_BOUNCING": 5, "MODE_ONTURNBKL": 6, "MODE_BLOCK": 7, "MODE_DIZZY": 8, "MODE_DEAD": 9}


class Fail(Exception):
    pass


class Tokens:
    """The program's code from `entry` on, as block starts ('B', addr, n) and instructions ('I', addr, text, c)."""

    def __init__(self, by_addr, nxt, entry, max_blocks=80):
        self.t = []
        a = entry
        for _ in range(max_blocks):
            if a is None:
                break
            b = by_addr[a]
            self.t.append(("B", b.addr, b.n))
            for ad, txt, cc in b.insns:
                self.t.append(("I", ad, txt.strip(), cc))
            a = nxt.get(a)
        self.p = 0

    def peek(self, k=0):
        return self.t[self.p + k] if self.p + k < len(self.t) else ("END",)

    def insn(self, want=None, prefix=None):
        t = self.peek()
        if t[0] != "I":
            raise Fail(f"block start where an instruction was expected at {self.where()}")
        if want is not None and t[2] != want:
            raise Fail(f"{t[2]!r} != {want!r} at {t[1]:08X}")
        if prefix is not None and not t[2].startswith(prefix):
            raise Fail(f"{t[2]!r} does not start with {prefix!r} at {t[1]:08X}")
        self.p += 1
        return t

    def blk(self, addr=None, n=None):
        t = self.peek()
        if t[0] != "B":
            raise Fail(f"expected a block start at {self.where()}")
        if addr is not None and t[1] != addr:
            raise Fail(f"block {t[1]:08X} != {addr:08X}")
        if n is not None and t[2] != n:
            raise Fail(f"block {t[1]:08X} has {t[2]} instructions, not {n}")
        self.p += 1
        return t

    def next_blk_addr(self):
        t = self.peek()
        if t[0] != "B":
            raise Fail(f"a call must end its block at {self.where()}")
        return t[1]

    def where(self):
        t = self.peek()
        return f"{t[1]:08X}" if len(t) > 1 else "end"


def tgt(tok):
    a = strikes.target_of((tok[1], tok[2], tok[3]))
    if a is None:
        raise Fail(f"no target in {tok[2]!r}")
    return a


def imm(tok):
    return strikes.imm((tok[1], tok[2], tok[3]))


def mode_of(text):
    name = text.split()[1].split(",")[0]
    if name not in MODES:
        raise Fail(f"unknown mode {name}")
    return MODES[name]


def p_setmode(T):
    T.insn("move a0,-*sp,1")
    T.insn("move *a13(PLYRMODE),a0")
    T.insn("cmpi MODE_DEAD,a0")
    done = tgt(T.insn(prefix="jreq "))
    s = T.blk(n=2)
    mode = imm(T.insn(prefix="movi MODE_"))
    T.insn("move a0,*a13(PLYRMODE)")
    pop = T.blk(addr=done)
    T.insn("move *sp+,a0,1")
    return ["SETMODE", mode, s[1], pop[1], pop[2]]


def p_sound(T):
    master = imm(T.insn(prefix="movi MASTER_SOUND_TABLE"))
    split = 0
    if T.peek()[0] == "B":
        split = T.blk(n=2)[1]
    T.insn("move *a0,a0,W")
    okay = tgt(T.insn(prefix="jrnn "))
    d = T.blk()
    default = imm(T.insn(prefix="movi DEFAULT_SOUND_TABLE"))
    dsplit = 0
    if d[2] == 1:
        dsplit = T.blk(n=2)[1]
    elif d[2] != 3:
        raise Fail("default sound block")
    T.insn("move *a0,a0,W")
    done = tgt(T.insn(prefix="jrz "))
    call = T.blk(addr=okay, n=1)
    T.insn("calla table_sound")
    if T.next_blk_addr() != done:
        raise Fail("sound: DONE is not after the call")
    return ["SOUND", master, split, d[1], dsplit, default, call[1], done]


def p_anim(T):
    anim = imm(T.insn(prefix="movi "))
    call = T.insn(prefix="calla change_anim1")
    which = call[2].split()[1]
    if which not in ("change_anim1a", "change_anim1"):
        raise Fail(which)
    return ["ANIM", anim, T.next_blk_addr(), 1 if which == "change_anim1a" else 0]


def p_anim24(T):
    T.insn("move *a13(FACING_DIR),a14")
    a2 = imm(T.insn(prefix="movi "))
    T.insn("btst MOVE_UP_BIT,a14")
    done = tgt(T.insn(prefix="jrnz "))
    alt = T.blk(n=1)
    a4 = imm(T.insn(prefix="movi "))
    call = T.blk(addr=done, n=1)
    which = T.insn(prefix="calla change_anim1")[2].split()[1]
    if which not in ("change_anim1a", "change_anim1"):
        raise Fail(which)
    return ["ANIM24", a2, a4, alt[1], call[1], T.next_blk_addr(), 1 if which == "change_anim1a" else 0]


def p_cline(T):
    """BAM / DOINK #punch_clothesline: near the ring centre and running toward the opponent (offsets fixed)."""
    first = T.insn("move *a13(MOVE_DIR),a1")
    base = first[1]
    T.insn("btst MOVE_LEFT_BIT,a1")
    lft = tgt(T.insn(prefix="jrnz "))
    T.blk(addr=base + 0x40, n=3)
    T.insn("move *a13(OBJ_XPOSINT),a0")
    k1 = strikes.cmpi_val((0, 0, T.insn(prefix="cmpi ")[3]))
    ok = tgt(T.insn(prefix="jrlt "))
    T.blk(addr=base + 0x90, n=1)
    T.insn("rets")
    T.blk(addr=lft, n=3)
    if lft != base + 0xA0:
        raise Fail("cline layout")
    T.insn("move *a13(OBJ_XPOSINT),a0")
    k2 = strikes.cmpi_val((0, 0, T.insn(prefix="cmpi ")[3]))
    if tgt(T.insn(prefix="jrgt ")) != ok:
        raise Fail("cline ok")
    T.blk(addr=base + 0xF0, n=1)
    T.insn("rets")
    T.blk(addr=ok, n=7)
    if ok != base + 0x100:
        raise Fail("cline layout")
    T.insn("move *a13(MOVE_DIR),a1")
    T.insn("move *a13(NEW_FACING_DIR),a0")
    T.insn("sll 5,a0")
    tbl = imm(T.insn(prefix="addi "))
    T.insn("move *a0,a0,L")
    T.insn("btst a0,a1")
    yes = tgt(T.insn(prefix="jrz "))
    T.blk(addr=base + 0x1B0, n=1)
    T.insn("rets")
    if yes != base + 0x1C0 or T.next_blk_addr() != yes:
        raise Fail("cline yes")
    return ["CLINE", base, k1, k2, tbl]


def step(T):
    t = T.peek()
    if t[0] == "B":
        T.p += 1
        return ["BLK", t[1], t[2]], False
    txt = t[2]
    nxt1 = T.peek(1)
    if txt == "rets":
        T.p += 1
        return ["RETS"], True
    if txt.startswith("jruc "):
        T.p += 1
        return ["GOTO", tgt(t)], True
    if txt == "calla ck_ignore":
        T.p += 1
        ret = T.blk(n=1)
        return ["IGNORE", ret[1], tgt(T.insn(prefix="jrc "))], False
    if txt == "calla get_opp_plyrmode":
        T.p += 1
        return ["OPPMODE", T.next_blk_addr()], False
    if txt.startswith("cmpi MODE_") and txt.endswith(",a0"):
        T.p += 1
        return ["MODE_EQ", strikes.cmpi_val(t[1:]), tgt(T.insn(prefix="jreq "))], False
    if txt == "move a0,-*sp,1":
        return p_setmode(T), False
    if txt == "clr a0" and nxt1[0] == "I" and nxt1[2] == "move a0,*a13(RUN_TIME)":
        T.p += 2
        return ["CLR_RUN"], False
    if txt == "move *a13(WHOIHIT),a0,L" and nxt1[0] == "I" and nxt1[2].startswith("movi MODE_"):
        T.p += 1
        mode = imm(T.insn(prefix="movi MODE_"))
        T.insn("move a14,*a0(PLYRMODE)")
        T.insn("move *a0(ANIMODE),a14")
        mask = int(re.search(r"&= 0x([0-9A-F]+)u", T.insn(prefix="andni ")[3]).group(1), 16)
        T.insn("move a14,*a0(ANIMODE)")
        return ["VICTIM_MODE", mode, mask], False
    m = re.match(r"move a0,\*a13\(\w+\)(,L)?$", nxt1[2]) if nxt1[0] == "I" else None
    if txt == "clr a0" and m:
        T.p += 2
        return ["CLR_FIELD", int(FIELD.search(nxt1[3]).group(1), 16), 1 if m.group(1) else 0], False
    if txt.startswith("movi ") and txt.endswith(",a0") and m and not nxt1[2].startswith("move a0,*a13(PLYRMODE)"):
        T.p += 2
        return ["SET_FIELD", imm(t), int(FIELD.search(nxt1[3]).group(1), 16), 1 if m.group(1) else 0], False
    if txt.startswith("movi MASTER_SOUND_TABLE"):
        return p_sound(T), False
    if txt.startswith("movi ") and txt.endswith(",a0") and nxt1[0] == "I" and nxt1[2].startswith("calla change_anim1"):
        return p_anim(T), False
    if txt == "move *a13(FACING_DIR),a14":
        return p_anim24(T), False
    if txt == "move *a13(FACING_DIR),a0":
        T.p += 1
        T.insn("move *a13(NEW_FACING_DIR),a1")
        T.insn("and a0,a1")
        T.insn("andi MOVE_LEFT|MOVE_RIGHT,a1")
        return ["FACING", tgt(T.insn(prefix="jrz "))], False
    if txt == "move *a13(OBJ_XVEL),a0,L":
        T.p += 1
        T.insn("sra 1,a0")
        T.insn("move a0,*a13(OBJ_XVEL),L")
        return ["HALVE"], False
    if txt == "move *a13(CLOSEST_XDIST),a1" and nxt1[0] == "I" and nxt1[2].startswith("cmpi "):
        T.p += 1
        k = strikes.cmpi_val((0, 0, T.insn(prefix="cmpi ")[3]))
        return ["XDIST_LT", k, tgt(T.insn(prefix="jrlt "))], False
    if txt == "move *a13(MOVE_DIR),a1" and nxt1[0] == "I" and nxt1[2] == "btst MOVE_LEFT_BIT,a1":
        return p_cline(T), False
    if txt.startswith("calla ") or txt.startswith("callr "):
        name = txt.split()[1]
        T.p += 1
        ret = T.next_blk_addr()
        if name in LEAVES:
            return ["CALLN", LEAVES.index(name), ret], False
        if name in OWNED:
            raise Fail(f"{name} outside its step")
        return ["CALLO", tgt(t), ret], False
    if re.match(r"move \*a13\(\w+\),a0$", txt) and nxt1[0] == "I" and nxt1[2].startswith("btst ") and \
            nxt1[2].endswith(",a0"):
        off = int(FIELD.search(t[3]).group(1), 16)
        T.p += 1
        bit = strikes.bit_of(T.insn(prefix="btst ")[1:])
        j = T.insn()
        if not (j[2].startswith("jrz ") or j[2].startswith("jrnz ")):
            raise Fail("field bit jump")
        return ["FIELDBIT", off, bit, 1 if j[2].startswith("jrnz") else 0, tgt(j)], False
    if txt.startswith("btst ") and txt.endswith(",a0") and nxt1[0] == "I" and \
            (nxt1[2].startswith("jrz ") or nxt1[2].startswith("jrnz ")):
        T.p += 1
        bit = strikes.bit_of(t[1:])
        j = T.insn()
        return ["BITJ", bit, 1 if j[2].startswith("jrnz") else 0, tgt(j)], False
    if txt.startswith("movi ") and txt.endswith(",a0") and not txt.startswith("movi MODE_") and nxt1[0] == "B":
        T.p += 1
        return ["SET_A0", imm(t)], False
    if txt == "move *a13(STICK_VAL_CUR),a0" and nxt1[0] == "I" and nxt1[2] == "move *a13(NEW_FACING_DIR),a1":
        T.p += 2
        T.insn("andi 0ch,a1")
        T.insn("cmp a0,a1")
        j = T.insn()
        if not (j[2].startswith("jrz ") or j[2].startswith("jrnz ")):
            raise Fail("stick face jump")
        return ["STICKFACE", 1 if j[2].startswith("jrnz") else 0, tgt(j)], False
    m = re.match(r"move \*a13\((\w+)\),a0$", txt)
    if m and nxt1[0] == "I" and (nxt1[2].startswith("jrz ") or nxt1[2].startswith("jrnz ")):
        f = FIELD.search(t[3])
        T.p += 1
        j = T.insn()
        return ["FIELDZ", int(f.group(1), 16), 0, 1 if j[2].startswith("jrnz") else 0, tgt(j)], False
    if txt == "move @PCNT,a14,L":
        pcnt = int(ABS.search(t[3]).group(1), 16)
        T.p += 1
        k = imm(T.insn(prefix="addi "))
        st = T.insn("move a14,*a13(SPECIAL_DAMAGE_TIME),L")
        dmg = imm(T.insn(prefix="movi "))
        nd = T.insn("move a14,*a13(NEXT_DAMAGE)")
        return ["SPDMG", pcnt, k, int(FIELD.search(st[3]).group(1), 16), dmg, int(FIELD.search(nd[3]).group(1), 16)], False
    raise Fail(f"no step for {txt!r} at {t[1]:08X}")


EXITS = {"GOTO": [1], "IGNORE": [2], "FACING": [1], "MODE_EQ": [2], "XDIST_LT": [2], "FIELDBIT": [4], "BITJ": [3],
         "STICKFACE": [2], "FIELDZ": [4]}


def parse_program(by_addr, nxt, entry):
    T = Tokens(by_addr, nxt, entry)
    steps = []
    while True:
        s, end = step(T)
        steps.append(s)
        if end:
            return steps


def exits(steps):
    return [s[i] for s in steps for i in EXITS.get(s[0], [])]


def collect(by_addr, nxt, entries):
    """Programs reachable from `entries` (through their exits): {addr: steps or Fail}."""
    progs, todo = {}, list(entries)
    while todo:
        a = todo.pop()
        if a in progs:
            continue
        try:
            progs[a] = parse_program(by_addr, nxt, a)
            todo += exits(progs[a])
        except Fail as e:
            progs[a] = e
    return progs


def analyse(gen):
    run = running.analyse(gen)
    hold = holds.analyse(gen)
    out = {}
    for m in strikes.MODULES:
        by_addr, nxt, labels = strikes.parse(os.path.join(gen, f"gsp_{m}.c"))
        r = run[m]
        local = next(l for l, a in labels.items() if a == r["z"] and l.endswith("#z")).split("#")[0]
        starts = sorted({a for l, a in labels.items() if l.startswith(local + "#")})
        chains = {}
        for a in starts:
            ch = strikes.parse_chain(by_addr, nxt, a)
            if ch:
                chains[a] = ch
        targets = {r["z"]}
        for ch in chains.values():
            for e in ch["entries"]:
                for k in ("single", "less", "more"):
                    if e.get(k):
                        targets.add(e[k])
        targets |= set(hold[m]["onturnbkl"]["handlers"])  # mode_onturnbkl's button handlers
        targets |= set(hold[m]["headhold"]["handlers"])   # mode_headhold's
        if hold[m]["oppoverhead"]:
            targets |= set(hold[m]["oppoverhead"]["handlers"])  # mode_oppoverhead's
        if hold[m]["choke"]:
            targets |= set(hold[m]["choke"]["handlers"])  # TAKER's chokehold / choking
        progs = collect(by_addr, nxt, targets)
        names = {}
        for l, a in labels.items():
            if a in progs:
                names.setdefault(a, []).append(l.split("#")[-1])
        out[m] = {"chains": chains, "progs": progs, "names": names}
    return out


def emit(res, path):
    L = ["// Generated by tools/moveprog.py from gen/c (move programs, mode_running's JJXM chains). Do not edit.", ""]
    for m, d in res.items():
        steps, progs = [], []
        for a in sorted(d["progs"]):
            p = d["progs"][a]
            if isinstance(p, Fail):
                continue
            first = len(steps)
            for s in p:
                vals = ", ".join(f"0x{v:X}u" for v in s[1:])
                steps.append(f"    {{S_{s[0]}, {{{vals}}}}},")
            name = "/".join(sorted(d["names"].get(a, ["?"])))
            progs.append(f"    {{0x{a:08X}u, {first}, {len(p)}, \"{m} {name}\"}},")
        L.append(f"const Step {m}_steps[] = {{")
        L += steps
        L.append("};")
        L.append(f"const Prog {m}_progs[] = {{")
        L += progs
        L.append("};")
        for a, ch in sorted(d["chains"].items()):
            L.append(f"const JEntry {m}_chain_{a:08X}_e[] = {{")
            for e in ch["entries"]:
                if "single" in e:
                    L.append(f"    {{0x{e['cmp']:08X}u, {e['cmp_n']}, 0x{e['mode']:X}, 0x{e['jr']:08X}u, true, 0x{e['single']:08X}u, 0, 0, 0, 0, 0}},")
                else:
                    L.append(f"    {{0x{e['cmp']:08X}u, {e['cmp_n']}, 0x{e['mode']:X}, 0x{e['jr']:08X}u, false, 0x{e['less']:08X}u, "
                             f"0x{e['dx_blk']:08X}u, {e['dx']}, 0x{e['dz_blk']:08X}u, {e['dz']}, 0x{e['more']:08X}u}},")
            L.append("};")
        L.append(f"const Chain {m}_chains[] = {{")
        for a, ch in sorted(d["chains"].items()):
            L.append(f"    {{0x{a:08X}u, 0x{ch['ret']:08X}u, 0x{ch['lockup']:08X}u, {m}_chain_{a:08X}_e, "
                     f"{len(ch['entries'])}}},")
        L.append("};")
        L.append("")
    L.append("const ProgW prog_ws[] = {")
    for m in res:
        L.append(f"    {{\"{m}\", {m}_steps, {m}_progs, sizeof({m}_progs) / sizeof({m}_progs[0]), {m}_chains, "
                 f"sizeof({m}_chains) / sizeof({m}_chains[0])}},")
    L.append("};")
    open(path, "w", newline="\n").write("\n".join(L) + "\n")


def main():
    res = analyse(sys.argv[1])
    for m, d in res.items():
        ok = [a for a, p in d["progs"].items() if not isinstance(p, Fail)]
        bad = {a: p for a, p in d["progs"].items() if isinstance(p, Fail)}
        print(f"{m}: chains {len(d['chains'])}, programs {len(ok)} ok, {len(bad)} not parsed")
        for a, e in sorted(bad.items()):
            print(f"   {a:08X} {'/'.join(d['names'].get(a, ['?']))}: {e}")
        if "-v" in sys.argv:
            for a in sorted(ok):
                print(f"   {a:08X} {'/'.join(d['names'].get(a, ['?']))}: " +
                      " ".join(s[0] for s in d["progs"][a]))
    if "--emit" in sys.argv:
        emit(res, sys.argv[sys.argv.index("--emit") + 1])


if __name__ == "__main__":
    sys.exit(main())
