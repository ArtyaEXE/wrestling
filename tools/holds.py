"""mode_headheld and mode_onturnbkl of the eight wrestler modules (the frames), for native tables.

    python holds.py GEN_C_DIR [--emit OUT.inc]

mode_headheld: choking (MODE_NOGRAVITY) -> mode_choking; bozo_check (a reversal: the original goes on); else, let go
and on the ground: (DOINK: a sound) the stand-up animation. mode_onturnbkl: stick down climbs down (SETMODE
CLIMBTURNBKL), else the button table (its handlers are move programs: moveprog.py takes them from here), then
ADD_IF_SILENT (JUMP_ROPES). Each module's code is checked against the expected shape.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import strikes  # noqa: E402
import modes_cmp  # noqa: E402


def texts(b):
    return [t.strip() for _, t, _ in b.insns]


def want(cond, what):
    if not cond:
        raise AssertionError(what)


def headheld(by_addr, nxt, labels):
    b = labels["mode_headheld"]
    b0 = by_addr[b]
    want(texts(b0)[:2] == ["move *a13(ANIMODE),a0", "btst MODE_NOGRAVITY_BIT,a0"] and
         texts(b0)[2] == "janz mode_choking", "headheld: choking test")
    d = {"base": b, "choking": strikes.target_of(b0.insns[2])}
    bz = by_addr[nxt[b]]
    want(bz.n == 1 and texts(bz)[0] in ("calla bozo_check", "callr bozo_check"), "headheld: bozo_check")
    d["bozo_blk"] = bz.addr
    r = by_addr[nxt[bz.addr]]
    want(r.n == 1 and texts(r)[0].startswith("jrnc "), "headheld: jrnc")
    d["bozo_ret"] = r.addr
    d["reversal"] = nxt[r.addr]
    want(texts(by_addr[d["reversal"]])[:2] == ["move a8,-*sp,1", "move a13,a8"], "headheld: reversal")
    f = by_addr[strikes.target_of(r.insns[0])]
    want(texts(f)[0] == "move *a13(ATTACH_PROC),a0,L" and texts(f)[1].startswith("jrnz ") and f.n == 2, "fail")
    d["fail"] = f.addr
    no_luck = strikes.target_of(f.insns[1])
    g = by_addr[nxt[f.addr]]
    want(texts(g)[:3] == ["move *a13(OBJ_YPOSINT),a0", "move *a13(GROUND_Y),a1", "cmp a1,a0"] and
         texts(g)[3].startswith("jrgt ") and strikes.target_of(g.insns[3]) == no_luck, "ground")
    d["gnd"] = g.addr
    at = nxt[g.addr]
    s = strikes.parse_wrsnd(by_addr, nxt, at)
    d["snd"] = None
    if s:
        d["snd"], at = s
    a = by_addr[at]
    want(a.n == 2 and texts(a)[0].startswith("movi ") and texts(a)[1] == "calla change_anim1a", "stand anim")
    d.update(anim_blk=a.addr, anim=strikes.imm(a.insns[0]))
    want(nxt[a.addr] == no_luck and texts(by_addr[no_luck]) == ["rets"], "no_luck")
    d["no_luck"] = no_luck
    return d


# mode_onturnbkl frame: (offset, n) of BAM's blocks, the same in every module (checked)
OTB = [(0x000, 3), (0x040, 2), (0x0A0, 4), (0x100, 2), (0x140, 1), (0x150, 1), (0x160, 3), (0x1C0, 4), (0x220, 4),
       (0x2C0, 1)]


def onturnbkl(by_addr, nxt, labels, ref):
    b = labels["mode_onturnbkl"]
    blocks, a = [], b
    for _ in OTB:
        blk = by_addr[a]
        blocks.append((blk.addr - b, blk.n, tuple(modes_cmp.norm(t) for _, t, _ in blk.insns)))
        a = nxt[a]
    if ref is not None:
        want(blocks == ref, "onturnbkl frame differs from BAM's")
    want([(o, n) for o, n, _ in blocks] == OTB, "onturnbkl layout")
    z = strikes.target_of(by_addr[b + 0x160].insns[2])
    want(texts(by_addr[z]) == ["rets"], "onturnbkl #z")
    tbl_insn = by_addr[b + 0x1C0].insns[1]
    local = tbl_insn[1].split()[1].split("#")[0]
    add = by_addr[b + 0x220]
    d = {"base": b, "anim": strikes.imm(by_addr[b + 0x40].insns[0]), "table": strikes.imm(tbl_insn), "z": z,
         "jump_ropes": strikes.imm(add.insns[1]), "add_if_silent": strikes.target_of(add.insns[3]),
         "local": local}
    want(texts(add)[2] == "movi 1000,a0", "ADD_IF_SILENT a0")
    # the button handlers: the scope's labels from #z on (moveprog.py parses them as programs)
    d["handlers"] = sorted({a for l, a in labels.items() if l.startswith(local + "#") and a >= z})
    return d, blocks


# mode_headhold after #fail: (offset from #fail, n), the same in every module (checked against BAM's)
HH_FAIL = [(0x000, 4), (0x070, 3), (0x0B0, 6), (0x160, 1), (0x170, 7), (0x230, 1), (0x240, 6), (0x2E0, 2),
           (0x320, 2)]


def headhold(by_addr, nxt, labels, ref):
    b = labels["mode_headhold"]
    d = {"base": b, "taker": None}
    b0 = by_addr[b]
    start = b
    if texts(b0)[0] == "move *a13(ANIBASE),a0,L":            # TAKER: the sliding choke reaching frame 6 -> chokehold
        want(b0.n == 3 and texts(b0)[2].startswith("jrnz "), "taker prefix")
        fr = by_addr[nxt[b]]
        want(fr.n == 5 and texts(fr)[0] == "move *a13(CUR_FRAME),a0,L" and texts(fr)[4] == "jrz mode_chokehold",
             "taker frame test")
        rt = by_addr[nxt[fr.addr]]
        want(texts(rt) == ["rets"], "taker rets")
        start = strikes.target_of(b0.insns[2])
        d["taker"] = {"anim": strikes.cmpi_val(b0.insns[1]), "frame_blk": fr.addr,
                      "frame_ptr": strikes.imm(fr.insns[1]), "chokehold": strikes.target_of(fr.insns[4]),
                      "rets": rt.addr, "norm": start}
    bz = by_addr[start]
    want(bz.n == 1 and texts(bz)[0] in ("calla bozo_check", "callr bozo_check"), "headhold bozo_check")
    d["bozo_blk"] = bz.addr
    r = by_addr[nxt[bz.addr]]
    want(r.n == 1 and texts(r)[0].startswith("jrnc "), "headhold jrnc")
    d["bozo_ret"] = r.addr
    fail = strikes.target_of(r.insns[0])
    at = nxt[r.addr]
    snd = []
    for _ in range(2):
        s = strikes.parse_wrsnd(by_addr, nxt, at)
        want(s, "headhold bozo sound")
        snd.append(s[0])
        at = s[1]
    p = by_addr[at]
    want(p.n == 4 and texts(p)[1:3] == ["move @PCNT,a14", "btst 0,a14"] and texts(p)[3].startswith("jrz "), "pcnt")
    tag = strikes.target_of(p.insns[3])
    alt = by_addr[nxt[p.addr]]
    want(alt.n == 1 and texts(alt)[0].startswith("movi ") and nxt[alt.addr] == tag, "pcnt alt")
    t = by_addr[tag]
    want(texts(t) == ["calla change_anim1a"] and texts(by_addr[nxt[tag]]) == ["rets"], "pcnt call")
    d.update(snd=snd, pcnt_blk=p.addr, anim1=strikes.imm(p.insns[0]), alt_blk=alt.addr, anim2=strikes.imm(alt.insns[0]),
             tag=tag, tag_ret=nxt[tag], fail=fail)
    blocks, a = [], fail
    for _ in HH_FAIL:
        blk = by_addr[a]
        blocks.append((blk.addr - fail, blk.n, tuple(modes_cmp.norm(x) for _, x, _ in blk.insns)))
        a = nxt[a]
    want([(o, n) for o, n, _ in blocks] == HH_FAIL, "headhold #fail layout")
    if ref is not None:
        want(blocks == ref, "headhold #fail differs from BAM's")
    disp = by_addr[fail + 0x0B0]
    d["table"] = strikes.imm(disp.insns[3])
    d["zsub"] = strikes.imm(by_addr[fail + 0x170].insns[1])
    local = disp.insns[3][1].split()[1].split("#")[0]
    end = fail + 0x320
    d["handlers"] = sorted({a for l, a in labels.items() if l.startswith(local + "#") and a > end})
    return d, blocks


# mode_oppoverhead (BAM, LEX, YOKO; the others' is a RETS): (offset, n), checked against BAM's
OOH = [(0x000, 2), (0x030, 2), (0x060, 3), (0x0A0, 3), (0x100, 4), (0x160, 2), (0x1A0, 4), (0x200, 3), (0x240, 7),
       (0x330, 2), (0x380, 2), (0x3E0, 1), (0x3F0, 6), (0x4C0, 6), (0x570, 1)]


def oppoverhead(by_addr, nxt, labels, ref):
    b = labels["mode_oppoverhead"]
    if texts(by_addr[b]) == ["rets"]:
        return None, ref
    blocks, a = [], b
    for _ in OOH:
        blk = by_addr[a]
        blocks.append((blk.addr - b, blk.n, tuple(modes_cmp.norm(x) for _, x, _ in blk.insns)))
        a = nxt[a]
    want([(o, n) for o, n, _ in blocks] == OOH, "oppoverhead layout")
    if ref is not None:
        want(blocks == ref, "oppoverhead differs from BAM's")
    want(strikes.target_of(by_addr[b + 0x060].insns[2]) == b + 0x570, "oppoverhead #no_interrupt")
    want(texts(by_addr[b + 0x0A0])[2] == "calla FIND_AND_KILL_ENDLESS", "oppoverhead kill")
    want(texts(by_addr[b + 0x330])[1] == "calla execute_walk", "oppoverhead walk")
    disp = by_addr[b + 0x4C0]
    local = disp.insns[3][1].split()[1].split("#")[0]
    d = {"base": b, "hold_anim": strikes.imm(by_addr[b + 0x380].insns[0]),
         "stand_anim": strikes.imm(by_addr[b + 0x3F0].insns[4]), "table": strikes.imm(disp.insns[3]),
         "kill": strikes.target_of(by_addr[b + 0x0A0].insns[2]), "walk": strikes.target_of(by_addr[b + 0x330].insns[1]),
         "handlers": sorted({x for l, x in labels.items() if l.startswith(local + "#") and x > b + 0x570})}
    return d, blocks


def choke(by_addr, nxt, labels):
    """TAKER's mode_chokehold (holding a choke: buttons) and mode_choking (choked: fall out when let go)."""
    b = labels["mode_chokehold"]
    if texts(by_addr[b]) == ["rets"]:
        return None
    t = [texts(by_addr[b + o]) for o in (0x000, 0x040, 0x090, 0x0D0, 0x130, 0x1E0)]
    want(t[0][0] == "move *a13(ATTACH_PROC),a0,L" and t[0][1].startswith("jrz "), "chokehold attach")
    want(t[1] == ["move *a0(ATTACH_PROC),a0,L", "cmp a13,a0", t[1][2]] and t[1][2].startswith("jrne "), "chokehold back")
    want(t[2][:2] == ["move *a13(ANIMODE),a0", "btst MODE_UNINT_BIT,a0"], "chokehold unint")
    want(t[3][:2] == ["move *a13(BUT_VAL_DOWN),a0", "andi 011111b,a0"], "chokehold buttons")
    want(t[4][:3] == ["move *a13(ATTACH_PROC),a1,L", "movk 30,a14", "move a14,*a1(IMMOBILIZE_TIME)"] and
         t[4][6] == "call a0", "chokehold call")
    want(t[5] == ["rets"], "chokehold no_interrupt")
    lost = strikes.target_of(by_addr[b].insns[1])
    want(strikes.target_of(by_addr[b + 0x040].insns[2]) == lost, "chokehold lost")
    for o, k in ((0x090, 2), (0x0D0, 2)):
        want(strikes.target_of(by_addr[b + o].insns[k]) == b + 0x1E0, "chokehold no_interrupt target")
    disp = by_addr[b + 0x130]
    local = disp.insns[4][1].split()[1].split("#")[0]
    c = labels["mode_choking"]
    ct = [texts(by_addr[c + o]) for o in (0x000, 0x030, 0x070)]
    want(ct[0][0] == "move *a13(ATTACH_PROC),a0,L" and ct[1][:2] == ["move *a0(ATTACH_PROC),a0,L", "cmp a13,a0"] and
         ct[2] == ["rets"], "choking")
    fall = strikes.target_of(by_addr[c].insns[1])
    want(strikes.target_of(by_addr[c + 0x030].insns[2]) == fall, "choking fall_out")
    return {"base": b, "lost": lost, "table": strikes.imm(disp.insns[4]), "choking": c, "fall": fall,
            "handlers": sorted({x for l, x in labels.items() if l.startswith(local + "#") and x > b + 0x1E0} |
                               {lost, fall})}


def analyse(gen):
    out, ref, href, oref = {}, None, None, None
    for m in strikes.MODULES:
        by_addr, nxt, labels = strikes.parse(os.path.join(gen, f"gsp_{m}.c"))
        o, blocks = onturnbkl(by_addr, nxt, labels, ref)
        if ref is None:
            ref = blocks
        h, hblocks = headhold(by_addr, nxt, labels, href)
        if href is None:
            href = hblocks
        oo, ob = oppoverhead(by_addr, nxt, labels, oref)
        if oo and oref is None:
            oref = ob
        out[m] = {"headheld": headheld(by_addr, nxt, labels), "onturnbkl": o, "headhold": h, "oppoverhead": oo,
                  "choke": choke(by_addr, nxt, labels)}
    return out


def wrsnd_c(s):
    if not s:
        return "{0, 0, 0, 0, 0, 0, 0, 0}"
    return (f"{{0x{s['master_blk']:08X}u, 0x{s['master_split']:08X}u, 0x{s['master']:08X}u, 0x{s['default_blk']:08X}u, "
            f"0x{s['default_split']:08X}u, 0x{s['default']:08X}u, 0x{s['call_blk']:08X}u, 0x{s['ret']:08X}u}}")


def emit(res, path):
    L = ["// Generated by tools/holds.py from gen/c (mode_headheld, mode_onturnbkl frames). Do not edit.", "",
         "const HoldW hold_ws[] = {"]
    for m, d in res.items():
        h, o = d["headheld"], d["onturnbkl"]
        L.append(f"    {{\"{m}\", {{0x{h['base']:08X}u, 0x{h['choking']:08X}u, 0x{h['bozo_blk']:08X}u, 0x{h['bozo_ret']:08X}u, "
                 f"0x{h['reversal']:08X}u, 0x{h['fail']:08X}u, 0x{h['gnd']:08X}u, {'true' if h['snd'] else 'false'}, "
                 f"{wrsnd_c(h['snd'])}, 0x{h['anim_blk']:08X}u, 0x{h['anim']:08X}u, 0x{h['no_luck']:08X}u}},")
        L.append(f"        {{0x{o['base']:08X}u, 0x{o['anim']:08X}u, 0x{o['table']:08X}u, 0x{o['z']:08X}u, "
                 f"0x{o['jump_ropes']:08X}u, 0x{o['add_if_silent']:08X}u}},")
        k = d["headhold"]
        tk = k["taker"]
        tks = (f"true, 0x{tk['anim']:08X}u, 0x{tk['frame_blk']:08X}u, 0x{tk['frame_ptr']:08X}u, 0x{tk['chokehold']:08X}u, "
               f"0x{tk['rets']:08X}u" if tk else "false, 0, 0, 0, 0, 0")
        L.append(f"        {{0x{k['base']:08X}u, {tks}, 0x{k['bozo_blk']:08X}u, 0x{k['bozo_ret']:08X}u, "
                 f"{{{wrsnd_c(k['snd'][0])}, {wrsnd_c(k['snd'][1])}}}, 0x{k['pcnt_blk']:08X}u, 0x{k['anim1']:08X}u, "
                 f"0x{k['alt_blk']:08X}u, 0x{k['anim2']:08X}u, 0x{k['tag']:08X}u, 0x{k['tag_ret']:08X}u, "
                 f"0x{k['fail']:08X}u, 0x{k['table']:08X}u, 0x{k['zsub']:08X}u}},")
        q = d["oppoverhead"]
        L.append(f"        {{0x{q['base']:08X}u, 0x{q['hold_anim']:08X}u, 0x{q['stand_anim']:08X}u, 0x{q['table']:08X}u, "
                 f"0x{q['kill']:08X}u, 0x{q['walk']:08X}u}}," if q else "        {0, 0, 0, 0, 0, 0},")
        k = d["choke"]
        L.append(f"        {{0x{k['base']:08X}u, 0x{k['lost']:08X}u, 0x{k['table']:08X}u, 0x{k['choking']:08X}u, "
                 f"0x{k['fall']:08X}u}}}}," if k else "        {0, 0, 0, 0, 0}},")
    L.append("};")
    open(path, "w", newline="\n").write("\n".join(L) + "\n")


def main():
    res = analyse(sys.argv[1])
    for m, d in res.items():
        h, o = d["headheld"], d["onturnbkl"]
        print(m, "headheld", hex(h["base"]), "snd" if h["snd"] else "", "| onturnbkl", hex(o["base"]),
              "handlers", " ".join(hex(a) for a in o["handlers"]))
        k = d["headhold"]
        print("   headhold", hex(k["base"]), "taker" if k["taker"] else "", "handlers",
              " ".join(hex(a) for a in k["handlers"]))
    if "--emit" in sys.argv:
        emit(res, sys.argv[sys.argv.index("--emit") + 1])


if __name__ == "__main__":
    sys.exit(main())
