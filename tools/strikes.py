"""The wrestlers' button handlers (#punch, #kick, ...) read from the generated code, for native tables.

    python strikes.py GEN_C_DIR [--stats] [--emit OUT.inc]

Each handler of the eight wrestler modules (BAM BRET DOINK LEX RAZOR SHAWN TAKER YOKO) starts with a JJXM chain
(JJXM.H): `calla get_opp_plyrmode`, then per opponent mode `cmpi MODE_x,a0 / jrne next` and either `jruc target` or
`cmpi dx,a1 / jrgt more / cmpi dz,a2 / jrgt more / jruc less`, ending in LOCKUP (`trap 29`, `rets`). Its targets are
mostly one "move": FACE24 (or one movi) of an animation, `calla change_anim1a` / `change_anim1`, WRSND (one or two
sounds from MASTER_SOUND_TABLE, else DEFAULT_SOUND_TABLE, through table_sound), `rets`. Block addresses cannot be
computed (jumps are short or long by distance), so they are taken from the generated code. Targets of any other shape
stay the original's.
"""
import re
import sys
import os

MODULES = ["BAM", "BRET", "DOINK", "LEX", "RAZOR", "SHAWN", "TAKER", "YOKO"]
HANDLERS = ["punch", "super_punch", "kick", "punchkick", "super_kick", "graboh", "block"]

CASE = re.compile(r"case 0x([0-9A-F]+)u: L_\w+: (?:GSP_NATIVE\(c, 0x[0-9A-F]+u\); )?GSP_ENTER\(c, 0x[0-9A-F]+u, (\d+)\)")
INSN = re.compile(r"GSP_TRACE_INSN\(c, 0x([0-9A-F]+)u\);(.*?)/\* (.+?) \*/\s*$")
LABEL = re.compile(r"^\s+/\* (\S+(?:, \S+)*) \*/\s*$")
GOTO = re.compile(r"goto L_([0-9A-F]+);")
CPC = re.compile(r"c->pc = (0x[0-9A-F]+)u")
HEX = re.compile(r"0x([0-9A-F]+)u")


class Block:
    def __init__(self, addr, n):
        self.addr, self.n, self.insns, self.labels = addr, n, [], []

    def __repr__(self):
        return f"{self.addr:08X}/{self.n}:" + "; ".join(t for _, t, _ in self.insns)


def parse(path):
    blocks, labels, pending = [], {}, []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = LABEL.match(line)
        if m:
            pending += m.group(1).split(", ")
            continue
        m = CASE.search(line)
        if m:
            b = Block(int(m.group(1), 16), int(m.group(2)))
            b.labels = pending
            for l in pending:
                labels[l] = b.addr
            pending = []
            blocks.append(b)
            continue
        m = INSN.search(line)
        if m and blocks:
            blocks[-1].insns.append((int(m.group(1), 16), m.group(3), m.group(2)))
    by_addr = {b.addr: b for b in blocks}
    order = [b.addr for b in blocks]
    nxt = {order[i]: order[i + 1] for i in range(len(order) - 1)}
    return by_addr, nxt, labels


def target_of(insn):
    """Jump target of the instruction (from the generated C), or None."""
    m = GOTO.search(insn[2])
    if m:
        return int(m.group(1), 16)
    m = CPC.search(insn[2])
    return int(m.group(1), 16) if m else None


def imm(insn):
    vals = [int(v, 16) for v in HEX.findall(insn[2])]
    return vals[0] if vals else None


def cmpi_val(insn):
    """The immediate of `cmpi K,reg` (gsp_sub(c, r, K, 0))."""
    m = re.search(r"gsp_sub\(c, c->r\[\d+\], 0x([0-9A-F]+)u", insn[2])
    return int(m.group(1), 16) if m else None


def parse_chain(by_addr, nxt, start):
    """JJXM chain at `start`: dict, or None if the code is not one."""
    b = by_addr.get(start)
    if not b or b.n != 1 or not b.insns[0][1].startswith("calla get_opp_plyrmode"):
        return None
    ret = nxt[start]
    chain = {"call": start, "ret": ret, "entries": []}
    cur = by_addr[ret]
    first = True
    while True:
        ins = cur.insns
        if ins and ins[0][1].startswith("trap 29"):
            chain["lockup"] = cur.addr
            return chain
        k = 2 if first else 0
        if first:
            if not (ins[0][1].startswith("move *a13(CLOSEST_XDIST),a1") and ins[1][1].startswith("move *a13(CLOSEST_ZDIST),a2")):
                return None
        if len(ins) != k + 2 or not ins[k][1].startswith("cmpi MODE_") or not ins[k + 1][1].startswith("jrne"):
            return None
        e = {"cmp": cur.addr, "cmp_n": cur.n, "mode": cmpi_val(ins[k]), "mode_name": ins[k][1].split()[1].split(",")[0],
             "next": target_of(ins[k + 1])}
        first = False
        body = by_addr[nxt[cur.addr]]
        if body.insns[0][1].startswith("jruc"):
            e["single"] = target_of(body.insns[0])
            e["jr"] = body.addr
        else:
            dz = by_addr[nxt[body.addr]]
            jr = by_addr[nxt[dz.addr]]
            ok = (body.n == 2 and body.insns[0][1].startswith("cmpi") and body.insns[1][1].startswith("jrgt") and
                  dz.n == 2 and dz.insns[0][1].startswith("cmpi") and dz.insns[1][1].startswith("jrgt") and
                  jr.n == 1 and jr.insns[0][1].startswith("jruc"))
            if not ok:
                return None
            e.update(dx_blk=body.addr, dx=cmpi_val(body.insns[0]), dz_blk=dz.addr, dz=cmpi_val(dz.insns[0]),
                     jr=jr.addr, more=target_of(body.insns[1]), more2=target_of(dz.insns[1]),
                     less=target_of(jr.insns[0]))
            if e["more"] != e["more2"]:
                return None
        if e["next"] != nxt[e["jr"]]:
            return None
        chain["entries"].append(e)
        cur = by_addr[e["next"]]


def parse_load(by_addr, nxt, addr, table, jump):
    """`movi TABLE+..,a0 / move *a0,a0,W / JUMP` in one block of 3, or split 1 + 2 by a label: dict or None."""
    a = by_addr.get(addr)
    if not a or not a.insns or not a.insns[0][1].startswith("movi " + table):
        return None
    if a.n == 3 and a.insns[1][1].startswith("move *a0,a0,W") and a.insns[2][1].startswith(jump):
        return {"blk": a.addr, "split": 0, "val": imm(a.insns[0]), "jump": a.insns[2], "end": nxt[a.addr]}
    if a.n == 1:
        b = by_addr[nxt[a.addr]]
        if b.n == 2 and b.insns[0][1].startswith("move *a0,a0,W") and b.insns[1][1].startswith(jump):
            return {"blk": a.addr, "split": b.addr, "val": imm(a.insns[0]), "jump": b.insns[1], "end": nxt[b.addr]}
    return None


def parse_wrsnd(by_addr, nxt, addr):
    """One WRSND sound at `addr`: (dict, address after it) or None."""
    m = parse_load(by_addr, nxt, addr, "MASTER_SOUND_TABLE", "jrnn")
    if not m:
        return None
    d = parse_load(by_addr, nxt, m["end"], "DEFAULT_SOUND_TABLE", "jrz")
    if not d:
        return None
    call = by_addr[d["end"]]
    if call.n != 1 or not call.insns[0][1].startswith("calla table_sound"):
        return None
    if target_of(m["jump"]) != call.addr:
        return None
    after = nxt[call.addr]
    if target_of(d["jump"]) != after:
        return None
    return {"master_blk": m["blk"], "master_split": m["split"], "master": m["val"], "default_blk": d["blk"],
            "default_split": d["split"], "default": d["val"], "call_blk": call.addr, "ret": after}, after


def parse_move(by_addr, nxt, addr):
    """A standard move at `addr`: dict or None."""
    b = by_addr.get(addr)
    if not b:
        return None
    mv = {"entry": addr}
    if b.n == 4 and b.insns[0][1].startswith("move *a13(FACING_DIR),a14") and b.insns[1][1].startswith("movi") and \
            b.insns[2][1].startswith("btst MOVE_UP_BIT,a14") and b.insns[3][1].startswith("jrnz"):
        four = by_addr[nxt[b.addr]]
        if four.n != 1 or not four.insns[0][1].startswith("movi"):
            return None
        call = by_addr[nxt[four.addr]]
        if target_of(b.insns[3]) != call.addr:
            return None
        mv.update(face=True, anim2=imm(b.insns[1]), anim4=imm(four.insns[0]), anim4_blk=four.addr)
    elif b.n == 2 and b.insns[0][1].startswith("movi") and b.insns[1][1].startswith("calla change_anim1"):
        call = b
        mv.update(face=False, anim=imm(b.insns[0]))
    else:
        return None
    if call is not b:
        if call.n != 1 or not call.insns[0][1].startswith("calla change_anim1"):
            return None
    which = call.insns[-1][1].split()[1]
    if which not in ("change_anim1a", "change_anim1"):
        return None
    mv.update(call_blk=call.addr, changer=which, ret=nxt[call.addr])
    sounds, at = [], nxt[call.addr]
    while True:
        r = parse_wrsnd(by_addr, nxt, at)
        if not r:
            break
        sounds.append(r[0])
        at = r[1]
    end = by_addr[at]
    if end.n != 1 or not end.insns[0][1].startswith("rets") or len(sounds) > 2:
        return None
    mv.update(sounds=sounds, rets=at)
    return mv


G_HAIR, G_STICKBIT, G_XDIST, G_STICKFACE = 0, 1, 2, 3
REGS = {"a0": 0, "a1": 1, "a2": 2, "a3": 3, "a14": 14}


def texts(b):
    return [t.strip() for _, t, _ in b.insns]


def bit_of(insn):
    m = re.search(r">> (\d+)\) & 1", insn[2])
    return int(m.group(1)) if m else None


def parse_guard(by_addr, nxt, addr):
    """A guard block (or three) at `addr` of a special move: dict or None. Its jump leaves for `target`."""
    b = by_addr.get(addr)
    if not b:
        return None
    t = texts(b)
    if b.n == 3 and t[0] == "move *a13(STICK_VAL_CUR),a0" and t[1].startswith("btst ") and t[2][:4] in ("jrnz", "jrz "):
        return {"kind": G_STICKBIT, "blk": addr, "param": bit_of(b.insns[1]), "jnz": t[2].startswith("jrnz"),
                "target": target_of(b.insns[2]), "end": nxt[addr]}
    if b.n == 3 and t[0] == "move *a13(CLOSEST_XDIST),a1" and t[1].startswith("cmpi") and t[2].startswith("jrgt"):
        return {"kind": G_XDIST, "blk": addr, "param": cmpi_val(b.insns[1]), "jnz": False,
                "target": target_of(b.insns[2]), "end": nxt[addr]}
    if b.n == 5 and t[:4] == ["move *a13(STICK_VAL_CUR),a0", "move *a13(NEW_FACING_DIR),a1", "andi 0ch,a1", "cmp a0,a1"] \
            and t[4][:4] in ("jrnz", "jrz "):
        return {"kind": G_STICKFACE, "blk": addr, "param": 0, "jnz": t[4].startswith("jrnz"),
                "target": target_of(b.insns[4]), "end": nxt[addr]}
    m = re.match(r"move \*a13\(CLOSEST_NUM\),(a\d+)$", t[0]) if t else None
    if b.n == 7 and m:
        r = m.group(1)
        want1 = [f"move *a13(CLOSEST_NUM),{r}", f"sll 5,{r}", f"addi process_ptrs,{r}", f"move *{r},{r},L",
                 f"move *{r}(PLYRMODE),a2", "cmpi MODE_DEAD,a2"]
        b2 = by_addr[nxt[addr]]
        b3 = by_addr[nxt[b2.addr]]
        want2 = ["move *a13(OBJ_XPOS),a1,L", f"move *{r}(OBJ_XPOS),a2,L", "sub a2,a1", "abs a1", "srl 16,a1"]
        want3 = [f"move *{r}(OBJ_CONTROL),{r}", f"andi M_FLIPH,{r}", "move *a13(OBJ_CONTROL),a0", "andi M_FLIPH,a0",
                 f"cmp a0,{r}"]
        if t[:6] == want1 and t[6].startswith("jrz") and b2.n == 7 and texts(b2)[:5] == want2 and \
                texts(b2)[5].startswith("cmpi") and texts(b2)[6].startswith("jrlt") and b3.n == 6 and \
                texts(b3)[:5] == want3 and texts(b3)[5].startswith("jrz") and r in REGS:
            tg = target_of(b.insns[6])
            if target_of(b2.insns[6]) == tg and target_of(b3.insns[5]) == tg:
                return {"kind": G_HAIR, "blk": addr, "blk2": b2.addr, "blk3": b3.addr, "reg": REGS[r],
                        "param": cmpi_val(b2.insns[5]), "jnz": False, "target": tg, "end": nxt[b3.addr]}
    return None


def parse_special(by_addr, nxt, addr):
    """Guards, then a standard move: dict or None."""
    guards, at = [], addr
    while True:
        g = parse_guard(by_addr, nxt, at)
        if not g:
            break
        guards.append(g)
        at = g["end"]
    if not guards or not parse_move(by_addr, nxt, at):
        return None
    return {"entry": addr, "guards": guards, "move": at}


def resolve(by_addr, nxt, addr, moves, specials, depth=0):
    """Collects the standard move or special move at `addr` (and what its guards lead to)."""
    if addr in moves or addr in specials or depth > 4:
        return
    mv = parse_move(by_addr, nxt, addr)
    if mv:
        moves[addr] = mv
        return
    sp = parse_special(by_addr, nxt, addr)
    specials[addr] = sp
    if sp:
        resolve(by_addr, nxt, sp["move"], moves, specials, depth + 1)
        for g in sp["guards"]:
            resolve(by_addr, nxt, g["target"], moves, specials, depth + 1)


def parse_block(by_addr, nxt, labels, local):
    """#block (std_block): optional `clr a0 / move a0,*a13(OBJ_XVEL),L` (YOKO), blocking_off, round_award, the block
    animation (one movi, or FACE24: RAZOR) with change_anim1 / 1a, BLOCK_WOOSH, BLOCK_TIME = 0, clrc; #no_blocking:
    setc. dict or None."""
    a = labels.get(f"{local}#block")
    if not a:
        return None
    d = {"entry": a, "prefix": 0}
    b = by_addr[a]
    if texts(b) == ["clr a0", "move a0,*a13(OBJ_XVEL),L"]:
        d["prefix"] = a
        b = by_addr[nxt[a]]
    t = texts(b)
    if b.n != 2 or t[0] != "move @blocking_off,a0" or not t[1].startswith("jrnz"):
        return None
    d["chk"] = b.addr
    noblk = by_addr[target_of(b.insns[1])]
    if texts(noblk) != ["setc", "rets"]:
        return None
    d["noblk"] = noblk.addr
    aw = by_addr[nxt[b.addr]]
    if texts(aw) != ["move a0,-*sp,1", "move a10,-*sp,1", "move a13,a0", "movi BLOCKS_AWD,a10", "calla round_award"]:
        return None
    d["award"] = aw.addr
    d["award_val"] = [int(v, 16) for v in HEX.findall(aw.insns[3][2])][0]
    pa = by_addr[nxt[aw.addr]]
    t = texts(pa)
    if t[:2] != ["move *sp+,a10,1", "move *sp+,a0,1"]:
        return None
    d["pop"] = pa.addr
    d["pop_n"] = pa.n
    if pa.n == 4 and t[2].startswith("movi") and t[3].startswith("calla change_anim1"):
        d.update(face=False, anim2=imm(pa.insns[2]), anim4=0, anim4_blk=0, call=pa.addr, changer=t[3].split()[1])
    elif pa.n == 6 and t[2] == "move *a13(FACING_DIR),a14" and t[3].startswith("movi") and \
            t[4] == "btst MOVE_UP_BIT,a14" and t[5].startswith("jrnz"):
        four = by_addr[nxt[pa.addr]]
        call = by_addr[nxt[four.addr]]
        if four.n != 1 or call.n != 1 or not texts(call)[0].startswith("calla change_anim1") or \
                target_of(pa.insns[5]) != call.addr:
            return None
        d.update(face=True, anim2=imm(pa.insns[3]), anim4=imm(four.insns[0]), anim4_blk=four.addr, call=call.addr,
                 changer=texts(call)[0].split()[1])
    else:
        return None
    if d["changer"] not in ("change_anim1", "change_anim1a"):
        return None
    w = by_addr[nxt[d["call"]]]
    if texts(w) != ["calla BLOCK_WOOSH"]:
        return None
    d["woosh"] = w.addr
    e = by_addr[nxt[w.addr]]
    if texts(e) != ["clr a0", "move a0,*a13(BLOCK_TIME)", "clrc", "rets"]:
        return None
    d["end"] = e.addr
    return d


def analyse(gen_dir):
    out = {}
    for mod in MODULES:
        by_addr, nxt, labels = parse(os.path.join(gen_dir, f"gsp_{mod}.c"))
        local = next(l.split("#")[0] for l in labels if l.endswith("#nblk"))
        handlers = {}
        for h in HANDLERS:
            start = labels.get(f"{local}#{h}")
            chain = parse_chain(by_addr, nxt, start) if start else None
            moves = {}
            direct = None
            if start and not chain:
                direct = parse_move(by_addr, nxt, start)
                if direct:
                    moves[start] = direct
            if chain:
                for e in chain["entries"]:
                    for t in (e.get("single"), e.get("less"), e.get("more")):
                        if t and t not in moves:
                            moves[t] = parse_move(by_addr, nxt, t)
            handlers[h] = {"start": start, "chain": chain, "moves": moves, "direct": bool(direct)}
        # special moves (guards + a standard move) wherever a chain leads to something that is not a standard move
        all_moves, specials = {}, {}
        for d in handlers.values():
            for t, mv in d["moves"].items():
                if mv:
                    all_moves[t] = mv
        for d in handlers.values():
            for t, mv in d["moves"].items():
                if not mv:
                    resolve(by_addr, nxt, t, all_moves, specials)
        handlers["_block"] = parse_block(by_addr, nxt, labels, local)
        handlers["_moves"] = all_moves
        handlers["_specials"] = {a: s for a, s in specials.items() if s}
        out[mod] = handlers
    return out


def stats(res):
    for mod, hs in res.items():
        line = []
        for h in HANDLERS:
            d = hs[h]
            if not d["chain"]:
                line.append(f"{h}:{'move' if d['direct'] else '-'}")
                continue
            mv = d["moves"]
            ok = sum(1 for v in mv.values() if v)
            line.append(f"{h}:{len(d['chain']['entries'])}e {ok}/{len(mv)}")
        print(mod, " ".join(line), f"specials:{len(hs['_specials'])}")


def emit(res, path):
    """C++ tables for src/native/strikes.cpp (generated: do not edit)."""
    L = ["// Generated by tools/strikes.py from gen/c (the wrestlers' button handlers). Do not edit.", ""]
    for wi, (mod, hs) in enumerate(res.items()):
        moves = hs["_moves"]
        for h in HANDLERS:
            d = hs[h]
            if not d["chain"]:
                continue
            ents = []
            for e in d["chain"]["entries"]:
                if "single" in e:
                    ents.append(f"    {{0x{e['cmp']:08X}u, {e['cmp_n']}, 0x{e['mode']:X}, 0x{e['jr']:08X}u, true, 0x{e['single']:08X}u, 0, 0, 0, 0, 0}},  // {e['mode_name']}")
                else:
                    ents.append(f"    {{0x{e['cmp']:08X}u, {e['cmp_n']}, 0x{e['mode']:X}, 0x{e['jr']:08X}u, false, 0x{e['less']:08X}u, "
                                f"0x{e['dx_blk']:08X}u, {e['dx']}, 0x{e['dz_blk']:08X}u, {e['dz']}, 0x{e['more']:08X}u}},  // {e['mode_name']}")
            c = d["chain"]
            L.append(f"const JEntry {mod}_{h}_e[] = {{")
            L += ents
            L.append("};")
            L.append(f"const Chain {mod}_{h} = {{0x{c['call']:08X}u, 0x{c['ret']:08X}u, 0x{c['lockup']:08X}u, {mod}_{h}_e, {len(ents)}}};")
            L.append("")
        L.append(f"const Move {mod}_moves[] = {{")
        for t in sorted(moves):
            m = moves[t]
            snd = []
            for s_ in m["sounds"]:
                snd.append(f"{{0x{s_['master_blk']:08X}u, 0x{s_['master_split']:08X}u, 0x{s_['master']:08X}u, 0x{s_['default_blk']:08X}u, "
                           f"0x{s_['default_split']:08X}u, 0x{s_['default']:08X}u, 0x{s_['call_blk']:08X}u, 0x{s_['ret']:08X}u}}")
            while len(snd) < 2:
                snd.append("{0, 0, 0, 0, 0, 0, 0, 0}")
            if m["face"]:
                anim = f"true, 0x{m['anim2']:08X}u, 0x{m['anim4']:08X}u, 0x{m['anim4_blk']:08X}u"
            else:
                anim = f"false, 0x{m['anim']:08X}u, 0, 0"
            L.append(f"    {{0x{t:08X}u, {anim}, 0x{m['call_blk']:08X}u, {'true' if m['changer'] == 'change_anim1a' else 'false'}, "
                     f"0x{m['ret']:08X}u, {len(m['sounds'])}, {{{', '.join(snd)}}}, 0x{m['rets']:08X}u}},")
        L.append("};")
        L.append("")
        guards, specs = [], []
        for a in sorted(hs["_specials"]):
            sp = hs["_specials"][a]
            first = len(guards)
            for g in sp["guards"]:
                guards.append(f"    {{{g['kind']}, 0x{g['blk']:08X}u, 0x{g.get('blk2', 0):08X}u, 0x{g.get('blk3', 0):08X}u, "
                              f"{g.get('reg', 0)}, 0x{g['param']:X}, {'true' if g['jnz'] else 'false'}, 0x{g['target']:08X}u}},")
            specs.append(f"    {{0x{a:08X}u, {first}, {len(sp['guards'])}, 0x{sp['move']:08X}u}},")
        if not guards:
            guards.append("    {0, 0, 0, 0, 0, 0, false, 0},  // none")
        L.append(f"const Guard {mod}_guards[] = {{")
        L += guards
        L.append("};")
        L.append(f"const Special {mod}_specials[] = {{")
        L += specs if specs else ["    {0, 0, 0, 0},  // none"]
        L.append("};")
        L.append("")
    L.append("const Wrestler wrestlers[] = {")
    for mod, hs in res.items():
        chains = ", ".join(f"&{mod}_{h}" if hs[h]["chain"] else "nullptr" for h in HANDLERS)
        starts = ", ".join(f"0x{hs[h]['start']:08X}u" if hs[h]["start"] else "0" for h in HANDLERS)
        direct = ", ".join("true" if hs[h]["direct"] else "false" for h in HANDLERS)
        nsp = len(hs["_specials"])
        b = hs["_block"]
        if b:
            blk = (f"{{0x{b['entry']:08X}u, 0x{b['prefix']:08X}u, 0x{b['chk']:08X}u, 0x{b['noblk']:08X}u, 0x{b['award']:08X}u, "
                   f"0x{b['award_val']:X}, 0x{b['pop']:08X}u, {b['pop_n']}, {'true' if b['face'] else 'false'}, "
                   f"0x{b['anim2']:08X}u, 0x{b['anim4']:08X}u, 0x{b['anim4_blk']:08X}u, 0x{b['call']:08X}u, "
                   f"{'true' if b['changer'] == 'change_anim1a' else 'false'}, 0x{b['woosh']:08X}u, 0x{b['end']:08X}u}}")
        else:
            blk = "{}"
        L.append(f"    {{\"{mod}\", {{{chains}}}, {{{starts}}}, {{{direct}}}, {mod}_moves, sizeof({mod}_moves) / sizeof({mod}_moves[0]), "
                 f"{mod}_guards, {mod}_specials, {nsp}, {blk}}},")
    L.append("};")
    open(path, "w", newline="\n").write("\n".join(L) + "\n")


def main():
    res = analyse(sys.argv[1])
    if "--stats" in sys.argv:
        stats(res)
    if "--emit" in sys.argv:
        emit(res, sys.argv[sys.argv.index("--emit") + 1])


if __name__ == "__main__":
    sys.exit(main())
