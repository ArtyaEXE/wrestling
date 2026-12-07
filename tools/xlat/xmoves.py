"""The wrestlers' moves as data, read from the source (for src/game/strikes.cpp): xgen writes them to moves.inc.

    python tools/xlat/xmoves.py [--emit FILE]      statistics (assembles the source)

In the eight wrestler modules (BAM BRET DOINK LEX RAZOR SHAWN TAKER YOKO), every JJXM chain (at a label), every
handler of a button table (#action_table), and what they lead to (targets, and the targets' own jumps):
  - a JJXM chain (JJXM.H): JJXM_INIT (`calla get_opp_plyrmode`, CLOSEST_XDIST to a1, CLOSEST_ZDIST to a2), then per
    opponent mode `cmpi MODE_x,a0 / jrne next` and either `jruc target` or `cmpi dx,a1 / jrgt more / cmpi dz,a2 /
    jrgt more / jruc less`; what follows the last one (JJXM_END: LOCKUP, RETS) is its end;
  - a move: a list of steps up to its RETS (or a jump away). Steps are the source's macros - FACE24 (or a movi)
    with change_anim1a / change_anim1, WRSND, SETMODE - calls, conditional jumps, and the plain register work of
    the moves' tests (loads of fields, compares, bit tests, masks, shifts). A move with anything else stays the
    original's.
The values are the assembler's: modes, distances, fields, animation addresses, sound slots and jump targets.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xasm  # noqa: E402
import xisa  # noqa: E402

MODULES = ['BAM', 'BRET', 'DOINK', 'LEX', 'RAZOR', 'SHAWN', 'TAKER', 'YOKO']
# The wrestlers' sequence modules (their animation scripts): the code their ANI_CODE steps call, where it is made of
# the same steps, is taken over as well. FINISEQ (the finishing moves' screens) is not a wrestler's.
SEQ_OWNER = {'BAM': 'BAM', 'HRT': 'BRET', 'DNK': 'DOINK', 'LEX': 'LEX', 'RZR': 'RAZOR', 'SHN': 'SHAWN', 'UND': 'TAKER',
             'YOK': 'YOKO'}
ANI_CODE = 30 + 0x8000  # ANIM.EQU

# step kinds (src/game/strikes.cpp: enum Op)
KINDS = ['RETS', 'JUMP', 'JCC', 'CALL', 'ANIM', 'SOUND', 'SETMODE', 'LD', 'ST', 'LDABS', 'STABS', 'CLR', 'MOVI',
         'MOVK', 'MOVR', 'CMPI', 'CMP', 'ADDI', 'SUB', 'AND', 'ANDI', 'ORI', 'BTSTK', 'BTSTR', 'SLL', 'SRL', 'SRA',
         'ABS', 'NEG', 'INC', 'DEC', 'ANDNI', 'XORI', 'OR', 'PUSHM', 'PULLM', 'CLRC', 'SETC', 'PUSH1',
         'PULL1', 'SLLR', 'SRLR', 'SRAR', 'CALLR', 'SUBI',
         'LMO', 'RL', 'RLR', 'SLA', 'CLIMB_COMMENT', 'JUMP_COMMENT', 'BUTTON_ACTION', 'WAIT_ANIMATION',
         'ROUND_AWARD', 'HOLD_REVERSAL', 'ATTACH_PUPPET', 'RESTART_HIT_ANIMATION', 'CHECK_LINKED_HEALTH']
K = {k: i for i, k in enumerate(KINDS)}
MAX_STEPS = 120


def norm(t):
    return re.sub(r'\s+', '', t).lower()


class Code:
    """One module's instructions in address order, with the assembler's values."""

    def __init__(self, mod):
        self.mod = mod
        self.ins = sorted(((mod.pc_of(st), st) for st in mod.stmts if st.kind == 'insn'), key=lambda x: x[0])
        self.index = {a: i for i, (a, _) in enumerate(self.ins)}

    def at(self, i):
        """(mnemonic, normalized operands, raw operands, addr, stmt) of instruction i, or None."""
        if i >= len(self.ins):
            return None
        a, st = self.ins[i]
        m, ops = st.arg
        return m.lower(), [norm(o) for o in ops], ops, a, st

    def addr(self, i):
        return self.ins[i][0] if i < len(self.ins) else None

    def value(self, i, text):
        a, st = self.ins[i]
        return self.mod.eval_expr(re.sub(r'\.[SsLl]$', '', text.strip()), st.idx, a) & 0xFFFFFFFF

    def target(self, i):
        return self.value(i, self.at(i)[2][0])

    def is_(self, i, m, *ops):
        x = self.at(i)
        return x is not None and x[0] == m and (not ops or x[1] == list(ops))


def chain(code, i, sym):
    """A JJXM chain at instruction i: (entries [(mode, dx, dz, less, more)], end addr), dx None for a plain jump."""
    if not (code.is_(i, 'calla') and code.target(i) == sym['get_opp_plyrmode'] and
            code.is_(i + 1, 'move', '*a13(closest_xdist)', 'a1') and code.is_(i + 2, 'move', '*a13(closest_zdist)', 'a2')):
        return None
    i += 3
    out = []
    while code.is_(i, 'cmpi') and code.at(i)[1][1] == 'a0' and code.is_(i + 1, 'jrne'):
        mode = code.value(i, code.at(i)[2][0])
        nxt = code.target(i + 1)
        if code.is_(i + 2, 'jruc') and code.addr(i + 3) == nxt:
            out.append((mode, None, None, code.target(i + 2), 0))
            i += 3
            continue
        if (code.is_(i + 2, 'cmpi') and code.at(i + 2)[1][1] == 'a1' and code.is_(i + 3, 'jrgt') and
                code.is_(i + 4, 'cmpi') and code.at(i + 4)[1][1] == 'a2' and code.is_(i + 5, 'jrgt') and
                code.is_(i + 6, 'jruc') and code.target(i + 3) == code.target(i + 5) and code.addr(i + 7) == nxt):
            out.append((mode, code.value(i + 2, code.at(i + 2)[2][0]), code.value(i + 4, code.at(i + 4)[2][0]),
                        code.target(i + 6), code.target(i + 3)))
            i += 7
            continue
        return None
    if not out or code.at(i) is None:
        return None
    if not code.is_(i, 'trap', '29') or not code.is_(i + 1, 'rets') or code.at(i + 1)[1]:
        raise ValueError(f'{code.at(i)[4].loc}: unexpected JJXM diagnostic tail')
    return out, code.addr(i)


def wrsnd(code, i, sym):
    """One WRSND sound at instruction i: (wrestler number, sound slot), or None."""
    if not (code.is_(i, 'movi') and code.at(i)[1][1] == 'a0' and code.is_(i + 1, 'move', '*a0', 'a0', 'w') and
            code.is_(i + 2, 'jrnn') and code.is_(i + 3, 'movi') and code.at(i + 3)[1][1] == 'a0' and
            code.is_(i + 4, 'move', '*a0', 'a0', 'w') and code.is_(i + 5, 'jrz') and code.is_(i + 6, 'calla') and
            code.target(i + 6) == sym['table_sound']):
        return None
    if code.target(i + 2) != code.addr(i + 6) or code.target(i + 5) != code.addr(i + 7):
        return None
    primary = code.value(i, code.at(i)[2][0])
    fallback = code.value(i + 3, code.at(i + 3)[2][0])
    master, defaults = sym['MASTER_SOUND_TABLE'], sym['DEFAULT_SOUND_TABLE']
    row_width = master - defaults
    wrestler, offset = divmod(primary - master, row_width)
    if (not master <= primary < sym['table_sound'] or offset % 16 or fallback != defaults + offset):
        raise ValueError(f'WRSND at {code.addr(i):08X}: mismatched table slots {primary:08X}/{fallback:08X}')
    return wrestler, offset // 16


def setmode(code, i):
    """SETMODE (MACROS.H) at instruction i: the mode, or None."""
    if not (code.is_(i, 'move', 'a0', '-*sp', '1') and code.is_(i + 1, 'move', '*a13(plyrmode)', 'a0') and
            code.is_(i + 2, 'cmpi', 'mode_dead', 'a0') and code.is_(i + 3, 'jreq') and
            code.is_(i + 4, 'movi') and code.at(i + 4)[1][1] == 'a0' and
            code.is_(i + 5, 'move', 'a0', '*a13(plyrmode)') and code.is_(i + 6, 'move', '*sp+', 'a0', '1') and
            code.target(i + 3) == code.addr(i + 6)):
        return None
    return code.value(i + 4, code.at(i + 4)[2][0])


def anim(code, i, sym):
    """FACE24 or a movi of an animation, then change_anim1a / change_anim1: ((anim2, anim4, 1a), length)."""
    n = 0
    anim4 = 0
    if (code.is_(i, 'move', '*a13(facing_dir)', 'a14') and code.is_(i + 1, 'movi') and code.at(i + 1)[1][1] == 'a0'
            and code.is_(i + 2, 'btst') and code.at(i + 2)[1][1] == 'a14' and code.value(i + 2, code.at(i + 2)[2][0]) == 0
            and code.is_(i + 3, 'jrnz') and code.is_(i + 4, 'movi') and code.at(i + 4)[1][1] == 'a0'
            and code.target(i + 3) == code.addr(i + 5)):
        anim2, anim4 = code.value(i + 1, code.at(i + 1)[2][0]), code.value(i + 4, code.at(i + 4)[2][0])
        n = 5
    elif code.is_(i, 'movi') and code.at(i)[1][1] == 'a0':
        anim2 = code.value(i, code.at(i)[2][0])
        n = 1
    else:
        return None
    if not code.is_(i + n, 'calla') or code.target(i + n) not in (sym['change_anim1a'], sym['change_anim1']):
        return None
    return (anim2, anim4, 1 if code.target(i + n) == sym['change_anim1a'] else 0), n + 1


def reg(text):
    """a0-a14 -> 0..14, else None."""
    r = xisa.reg(text.strip())
    return r[1] if r and r[0] == 'a' and r[1] <= 14 else None


def field_of(ops, k):
    if len(ops) <= k:
        return 0
    f = ops[k].strip().upper()
    return {'L': 1, '1': 1, 'W': 0, '0': 0}.get(f)


def plain(code, i):
    """One plain instruction as a step (kind, r, s, fld, a, b), or None."""
    m, nops, ops, _, _ = code.at(i)
    if m == 'move' and len(ops) in (2, 3):
        f = field_of(ops, 2)
        if f is None:
            return None
        src, dst = xisa.operand(ops[0]), xisa.operand(ops[1])
        rd, rs = reg(ops[1]), reg(ops[0])
        if dst[0] == 'predec' and dst[1][0] == 'sp' and rs is not None and f == 1:
            return K['PUSH1'], rs, 0, 0, 0, 0
        if src[0] == 'postinc' and src[1][0] == 'sp' and rd is not None and f == 1:
            return K['PULL1'], rd, 0, 0, 0, 0
        if src[0] == 'reg' and dst[0] == 'reg':
            return (K['MOVR'], rd, rs, 0, 0, 0) if rd is not None and rs is not None and len(ops) == 2 else None
        if src[0] in ('disp', 'ind') and rd is not None:
            base = src[1][1] if src[1][0] == 'a' and src[1][1] <= 14 else None
            if base is None:
                return None
            d = code.value(i, src[2]) if src[0] == 'disp' else 0
            return K['LD'], rd, base, f, d & 0xFFFF, 0
        if dst[0] in ('disp', 'ind') and rs is not None:
            base = dst[1][1] if dst[1][0] == 'a' and dst[1][1] <= 14 else None
            if base is None:
                return None
            d = code.value(i, dst[2]) if dst[0] == 'disp' else 0
            return K['ST'], rs, base, f, d & 0xFFFF, 0
        if src[0] == 'abs' and rd is not None:
            return K['LDABS'], rd, 0, f, code.value(i, src[1]), 0
        if dst[0] == 'abs' and rs is not None:
            return K['STABS'], rs, 0, f, code.value(i, dst[1]), 0
        return None
    one = {'clr': 'CLR', 'abs': 'ABS', 'neg': 'NEG', 'inc': 'INC', 'dec': 'DEC'}
    if m in one and len(ops) == 1 and reg(ops[0]) is not None:
        return K[one[m]], reg(ops[0]), 0, 0, 0, 0
    if m in ('clrc', 'setc') and not ops:
        return K[m.upper()], 0, 0, 0, 0, 0
    if m in ('mmtm', 'mmfm') and len(ops) > 1 and norm(ops[0]) == 'sp':
        regs = [reg(o) for o in ops[1:]]
        if None in regs:
            return None
        return K['PUSHM' if m == 'mmtm' else 'PULLM'], 0, 0, 0, sum(1 << x for x in regs), 0
    if m == 'lmo' and len(ops) == 2 and reg(ops[0]) is not None and reg(ops[1]) is not None:
        return K['LMO'], reg(ops[1]), reg(ops[0]), 0, 0, 0
    if m in ('sll', 'srl', 'sra', 'rl') and len(ops) == 2 and reg(ops[1]) is not None and xisa.is_reg(ops[0]):
        return (K[m.upper() + 'R'], reg(ops[1]), reg(ops[0]), 0, 0, 0) if reg(ops[0]) is not None else None
    imm = {'movi': 'MOVI', 'movk': 'MOVK', 'cmpi': 'CMPI', 'addi': 'ADDI', 'addk': 'ADDI', 'andi': 'ANDI',
           'subi': 'SUBI', 'subk': 'SUBI',
           'andni': 'ANDNI', 'ori': 'ORI', 'xori': 'XORI', 'sll': 'SLL', 'rl': 'RL', 'sla': 'SLA', 'srl': 'SRL', 'sra': 'SRA'}
    if m in imm and len(ops) == 2 and reg(ops[1]) is not None and not xisa.is_reg(ops[0]):
        return K[imm[m]], reg(ops[1]), 0, 0, code.value(i, ops[0]), 0
    if m == 'btst' and len(ops) == 2 and reg(ops[1]) is not None:
        if xisa.is_reg(ops[0]):
            return (K['BTSTR'], reg(ops[1]), reg(ops[0]), 0, 0, 0) if reg(ops[0]) is not None else None
        return K['BTSTK'], reg(ops[1]), 0, 0, code.value(i, ops[0]) & 31, 0
    two = {'cmp': 'CMP', 'sub': 'SUB', 'and': 'AND', 'or': 'OR'}
    if m in two and len(ops) == 2 and reg(ops[0]) is not None and reg(ops[1]) is not None:
        return K[two[m]], reg(ops[1]), reg(ops[0]), 0, 0, 0
    return None


def saved_move_effect(code, i, sym):
    """Recognize a complete save/call/restore region with known callees."""
    def step(op, dest=0, src=0, value=0, field=0):
        return K[op], dest, src, field, value, 0

    first = plain(code, i)
    payload = None
    if first == step('PUSH1', 0):
        expected = (first, step('PUSH1', 10), step('MOVR', 0, 13), None,
                    step('CALL', value=sym['round_award']), step('PULL1', 10), step('PULL1', 0))
        kind = 'ROUND_AWARD'
        payload = step('MOVI', 10)
    elif first == step('PUSH1', 8):
        expected = (first, step('MOVR', 8, 13), step('CALL', value=sym['DO_REVERSAL']),
                    step('CALL', value=sym['DO_REVERSAL_MESS']), step('PULL1', 8))
        kind = 'HOLD_REVERSAL'
    elif first == step('PUSH1', 13) and code.is_(i + 1, 'move', 'a13', 'a10'):
        expected = (first, step('MOVR', 10, 13), step('MOVR', 13, 14),
                    step('CALL', value=sym['hit_puppet_even_if_dead']), step('PULL1', 13))
        kind = 'ATTACH_PUPPET'
    elif first == step('PUSH1', 13):
        expected = (first, step('LD', 13, 13, code.value(i, 'WHOIHIT'), field=1),
                    step('LD', 0, 13, code.value(i, 'WRESTLERNUM')), step('MOVR', 1, 0),
                    step('SLL', 0, value=5), None, step('LD', 0, 0, field=1),
                    step('CALL', value=sym['change_anim1a']), step('PULL1', 13))
        kind = 'RESTART_HIT_ANIMATION'
        payload = step('ADDI', 0)
    elif first == step('PUSHM', value=(1 << 10) | (1 << 13)):
        expected = (first, step('MOVR', 10, 13), step('LD', 13, 2, field=1),
                    step('CALL', value=sym['get_health']), step('PULLM', value=(1 << 10) | (1 << 13)))
        kind = 'CHECK_LINKED_HEALTH'
    else:
        return None

    value = 0
    for offset, wanted in enumerate(expected):
        current = code.at(i + offset)
        if current is None:
            return None
        mnemonic = current[0]
        actual = (step('CALL', value=code.target(i + offset)) if mnemonic in ('calla', 'callr')
                  else plain(code, i + offset))
        if wanted is None:
            if actual is None or (*actual[:4], 0, actual[5]) != payload:
                return None
            value = actual[4]
        elif actual != wanted:
            return None
    return step(kind, value=value), len(expected)


def program(code, i, sym):
    """The steps of a move at instruction i (up to its RETS or a jump away), or None."""
    steps = []
    while len(steps) < MAX_STEPS and code.at(i) is not None:
        m, _, ops, _, _ = code.at(i)
        if m in ('move', 'mmtm'):
            effect = saved_move_effect(code, i, sym)
            if effect is not None:
                step, consumed = effect
                steps.append(step)
                i += consumed
                continue
        if code.is_(i + 2, 'movi', '1000', 'a0') and code.is_(i + 3, 'calla', 'add_if_silent'):
            climb = code.is_(i, 'move', '*a13(wrestlernum)', 'a5') and code.is_(i + 1, 'movi', 'climb_ropes', 'a2')
            jump = code.is_(i, 'move', '*a13(plyrnum)', 'a5') and code.is_(i + 1, 'movi', 'jump_ropes', 'a2')
            if climb or jump:
                steps.append((K['CLIMB_COMMENT' if climb else 'JUMP_COMMENT'], 0, 0, 0, 0, 0))
                i += 4
                continue
        mode = setmode(code, i)
        if mode is not None:
            steps.append((K['SETMODE'], 0, 0, 0, mode, 0))
            i += 7
            continue
        s = wrsnd(code, i, sym)
        if s:
            steps.append((K['SOUND'], 0, 0, 0, s[0], s[1]))
            i += 7
            continue
        a = anim(code, i, sym)
        if a:
            (anim2, anim4, is1a), n = a
            steps.append((K['ANIM'], 0, 0, is1a, anim2, anim4))
            i += n
            continue
        if m == 'rets':
            if ops:
                return None
            steps.append((K['RETS'], 0, 0, 0, 0, 0))
            return steps
        if m in ('jruc', 'jauc'):
            steps.append((K['JUMP'], 0, 0, 0, code.target(i), 0))
            return steps
        if (m.startswith('jr') or m.startswith('ja')) and m[2:] in xisa.CONDS:
            steps.append((K['JCC'], xisa.CONDS[m[2:]], 0, 0, code.target(i), 0))
            i += 1
            continue
        if m == 'call' and len(ops) == 1 and reg(ops[0]) is not None:  # call aN
            steps.append((K['CALLR'], reg(ops[0]), 0, 0, 0, 0))
            i += 1
            continue
        if m in ('calla', 'callr') and len(ops) == 1:
            steps.append((K['CALL'], 0, 0, 0, code.target(i), 0))
            i += 1
            continue
        p = plain(code, i)
        if p is None:
            return None
        steps.append(p)
        i += 1
    return None


def jump_targets(steps):
    return [s[4] for s in steps if s[0] in (K['JUMP'], K['JCC'])]


def action_tables(mod):
    """The entries of the module's button tables (#action_table) and its mode table (#mode_table): .long handler,
    ... after the label."""
    out = []
    for name, lab in mod.labels.items():
        if not name.endswith(('#action_table', '#mode_table')):
            continue
        for st in mod.stmts[lab.idx + 1:]:
            if st.kind == 'label':
                if st.arg in mod.labels and mod.labels[st.arg] is not st:
                    break
                break
            if st.kind != 'data' or st.arg[0] != '.long':
                break
            for t in st.arg[1]:
                try:
                    out.append(mod.eval_expr(t, st.idx) & 0xFFFFFFFF)
                except Exception:
                    pass
    return out


SHARED_ACTIONS = {
    'change_anim1a': 'restart_move_animation',
    'execute_walk': 'walk_move',
    'master_keep_attached': 'keep_move_hold',
    'flash_white': 'flash_move_screen',
}


def move_symbols(asm):
    sym = {}
    for mod in asm.modules:
        for n in ('get_opp_plyrmode', 'table_sound', 'MASTER_SOUND_TABLE', 'DEFAULT_SOUND_TABLE',
                  'change_anim1', 'round_award', 'DO_REVERSAL',
                  'DO_REVERSAL_MESS', 'hit_puppet_even_if_dead', 'get_health', *SHARED_ACTIONS):
            if n in mod.labels and n not in sym and mod.labels[n].sect == '.text':
                sym[n] = mod.label_value(n)
    return sym


def find(asm):
    """{addr: ('chain', module index, entries, end) or ('prog', module index, steps)}."""
    sym = move_symbols(asm)
    out = {}
    for mod in asm.modules:
        if mod.name.upper() not in MODULES:
            continue
        w = MODULES.index(mod.name.upper())
        code = Code(mod)
        todo = []  # the chains (at labels), then what they lead to
        for name in mod.labels:
            try:
                a = mod.label_value(name)
            except Exception:
                continue
            i = code.index.get(a)
            if i is not None and a not in out:
                c = chain(code, i, sym)
                if c:
                    out[a] = ('chain', w) + c
                    todo += [t for e in c[0] for t in e[3:5] if t]
        todo += action_tables(mod)
        seen = set()
        while todo:
            a = todo.pop()
            if a in seen or a in out:
                continue
            seen.add(a)
            i = code.index.get(a)
            if i is None:
                continue
            c = chain(code, i, sym)
            if c:
                out[a] = ('chain', w) + c
                todo += [t for e in c[0] for t in e[3:5] if t]
                continue
            p = program(code, i, sym)
            if p:
                out[a] = ('prog', w, p)
                todo += jump_targets(p)
    sequence_programs(asm, sym, out)
    return out


def ani_code_targets(mod):
    """The code addresses after ANI_CODE (WL ANI_CODE,label) in a module's scripts."""
    out, after_code = [], False
    for st in mod.stmts:
        if st.kind != 'data':
            after_code = False
            continue
        directive, operands = st.arg
        for operand in operands:
            try:
                value = mod.eval_expr(operand, st.idx) & 0xffffffff
            except Exception:
                value = None
            if after_code and directive == '.long' and value:
                out.append(value)
            after_code = directive == '.word' and value == ANI_CODE
    return out


def sequence_programs(asm, sym, out):
    """Add the sequence modules' ANI_CODE handlers made of steps (and what they lead to) to `out`."""
    for mod in asm.modules:
        name = mod.name.upper()
        owner = SEQ_OWNER.get(name[:3]) if 'SEQ' in name and name != 'FINISEQ' else None
        if owner is None:
            continue
        w = MODULES.index(owner)
        code = Code(mod)
        todo = [a for a in ani_code_targets(mod) if a in code.index]
        seen = set()
        while todo:
            a = todo.pop()
            if a in seen or a in out:
                continue
            seen.add(a)
            p = program(code, code.index[a], sym)
            if p:
                out[a] = ('prog', w, p)
                todo += jump_targets(p)
                todo += [s[4] for s in p if s[0] == K['CALL'] and s[4] in code.index]


def secret_entries(mod):
    """The first pointer in a fighter's list tests held buttons. Each input sequence ends in an action pointer."""
    labels = {mod.label_value(name): lab for name, lab in mod.labels.items() if lab.sect == '.text'}
    table = next(lab for name, lab in mod.labels.items() if name.endswith('_secret_moves') and lab.sect == '.text')

    def data(label):
        for st in mod.stmts[label.idx + 1:]:
            if st.kind == 'label':
                continue
            if st.kind != 'data':
                break
            directive, operands = st.arg
            for operand in operands:
                yield directive, mod.eval_expr(operand, st.idx) & 0xffffffff

    def pointer(item):
        kind, value = item
        if kind != '.long':
            raise ValueError(f'{mod.name}: expected a pointer in the secret move list')
        return value

    entries = iter(data(table))
    roots = {pointer(next(entries))}
    for item in entries:
        address = pointer(item)
        if not address:
            return roots
        sequence = iter(data(labels[address]))
        for kind, value in sequence:
            if kind != '.word':
                raise ValueError(f'{mod.name}: missing input window at {address:08x}')
            if value & 0x8000:
                roots.add(pointer(next(sequence)))
                break
            mask_kind, _ = next(sequence)
            if mask_kind != '.word':
                raise ValueError(f'{mod.name}: missing input mask at {address:08x}')
        else:
            raise ValueError(f'{mod.name}: unfinished secret input sequence at {address:08x}')
    raise ValueError(f'{mod.name}: unterminated secret move list')


def secret_programs(asm):
    sym = move_symbols(asm)
    result, public = {}, set()
    for mod in asm.modules:
        if mod.name.upper() not in MODULES:
            continue
        wrestler = MODULES.index(mod.name.upper())
        code = Code(mod)
        roots = secret_entries(mod)
        public.update(roots)
        pending = list(roots)
        while pending:
            addr = pending.pop()
            if addr in result:
                continue
            i = code.index.get(addr)
            steps = program(code, i, sym) if i is not None else None
            if not steps:
                raise ValueError(f'{mod.name}: unsupported secret move at {addr:08x}')
            result[addr] = ('prog', wrestler, steps)
            pending.extend(jump_targets(steps))
            pending.extend(s[4] for s in steps if s[0] == K['CALL'] and s[4] in code.index)
    return result, public


def move_playback(steps):
    """Read a complete move with one optional mode and animation, preserving the timing of its sound cues."""
    if not steps or steps[-1][0] != K['RETS']:
        return None
    pos = 0
    mode = animation = None
    if steps[pos][0] == K['SETMODE']:
        mode = steps[pos][4]
        pos += 1
    sounds = []
    while steps[pos][0] == K['SOUND']:
        sounds.append(tuple(steps[pos][4:6]))
        pos += 1
    before_animation = len(sounds)
    if steps[pos][0] == K['ANIM']:
        _, _, _, restart, forward, reverse = steps[pos]
        animation = (restart, forward, reverse)
        pos += 1
    while steps[pos][0] == K['SOUND']:
        sounds.append(tuple(steps[pos][4:6]))
        pos += 1
    return (mode, animation, before_animation, sounds) if pos == len(steps) - 1 else None


def wrestler_field_action(body, flags, velocities):
    """Recognize a complete returning update to a wrestler field. Retain its observable scratch register."""
    if not body or body[-1] != (K['RETS'], 0, 0, 0, 0, 0):
        return None
    if len(body) == 3:
        immediate, store, _ = body
        value, field = immediate[4], store[4]
        if (field in velocities and immediate == (K['MOVI'], 0, 0, 0, value, 0) and
                store == (K['ST'], 0, 13, 1, field, 0)):
            return f'set_move_velocity<{velocities[field]}, 0x{value:08X}u>'
    if len(body) == 4:
        load, modify, store, _ = body
        scratch, field, mask = load[1], load[4], modify[4]
        operation = {K['ORI']: 'set', K['ANDNI']: 'clear'}.get(modify[0])
        if (operation and (field, mask) in flags and scratch in (0, 1, 14) and
                load == (K['LD'], scratch, 13, 0, field, 0) and
                modify == (modify[0], scratch, 0, 0, mask, 0) and
                store == (K['ST'], scratch, 13, 0, field, 0)):
            return f'change_move_flag<{flags[field, mask]}, A{scratch}, MoveFlag::{operation}>'
    return None


def animation_loop_action(body, programs, counter, mode, status):
    """Recognize #inc_loop only when both exits change MODE_STATUS and return."""
    if len(body) != 9:
        return None
    limit, target = body[3][4], body[4][4]
    if limit not in (2, 3):
        return None
    if body[:5] != [(K['LD'], 0, 13, 0, counter, 0), (K['INC'], 0, 0, 0, 0, 0),
                    (K['ST'], 0, 13, 0, counter, 0), (K['CMPI'], 0, 0, 0, limit, 0),
                    (K['JCC'], xisa.CONDS['gt'], 0, 0, target, 0)]:
        return None
    load = (K['LD'], 1, 13, 0, mode, 0)
    store = (K['ST'], 1, 13, 0, mode, 0)
    ret = (K['RETS'], 0, 0, 0, 0, 0)
    exit_prog = programs.get(target)
    if (body[5:] == [load, (K['ANDNI'], 1, 0, 0, status, 0), store, ret] and
            exit_prog and exit_prog[0] == 'prog' and
            exit_prog[2] == [load, (K['ORI'], 1, 0, 0, status, 0), store, ret]):
        return f'advance_animation_loop<{limit}>'
    return None


FIELD_RULE_OPS = set('RETS JUMP JCC LD ST LDABS STABS MOVI MOVK MOVR CLR ADDI SUBI '
                     'ORI ANDNI XORI ANDI SLL SRA NEG ABS CMPI BTSTK CLRC SETC'.split())


def direct_condition(flags, cc):
    """The jump condition as a C++ test of the game's own values when the flags came from a known
    instruction (the TMS34010 conditions: xisa.CONDS). None: the flags came from outside the block."""
    if not flags:
        return None
    kind = flags[0]
    if kind == 'cmp':
        lhs, rhs = flags[1], flags[2]
        tests = {0: 'true', 10: f'{lhs} == {rhs}', 11: f'{lhs} != {rhs}',
                 2: f'{lhs} <= {rhs}', 3: f'{lhs} > {rhs}', 8: f'{lhs} < {rhs}', 9: f'{lhs} >= {rhs}',
                 4: f'static_cast<int32_t>({lhs}) < static_cast<int32_t>({rhs})', 5: f'static_cast<int32_t>({lhs}) >= static_cast<int32_t>({rhs})',
                 6: f'static_cast<int32_t>({lhs}) <= static_cast<int32_t>({rhs})', 7: f'static_cast<int32_t>({lhs}) > static_cast<int32_t>({rhs})'}
        return tests.get(cc)
    if kind == 'btst':
        value, bit = flags[1], flags[2]
        tests = {10: f'(({value} >> ({bit})) & 1) == 0', 11: f'(({value} >> ({bit})) & 1) != 0'}
        return tests.get(cc)
    if kind == 'value':  # set_result_flags: N/Z from the value, V cleared, carry unchanged
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0', 14: f'static_cast<int32_t>({value}) < 0',
                 15: f'static_cast<int32_t>({value}) >= 0', 1: f'static_cast<int32_t>({value}) > 0',
                 4: f'static_cast<int32_t>({value}) < 0', 5: f'static_cast<int32_t>({value}) >= 0',
                 6: f'static_cast<int32_t>({value}) <= 0', 7: f'static_cast<int32_t>({value}) > 0',
                 12: 'false', 13: 'true'}
        return tests.get(cc)
    if kind == 'addsub':  # gsp_add/sub: N/Z are the result's; the carry and overflow are not tracked
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0', 14: f'static_cast<int32_t>({value}) < 0',
                 15: f'static_cast<int32_t>({value}) >= 0', 1: f'static_cast<int32_t>({value}) > 0'}
        return tests.get(cc)
    if kind == 'shift_z':  # SLL/SRL/RL: only Z is updated, N keeps its old value
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0'}
        return tests.get(cc)
    if kind == 'shift_nz':  # SLA/SRA: N/Z are the result's
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0', 14: f'static_cast<int32_t>({value}) < 0',
                 15: f'static_cast<int32_t>({value}) >= 0', 1: f'static_cast<int32_t>({value}) > 0'}
        return tests.get(cc)
    if kind == 'lmo':  # LMO's Z is the *input*'s zero test, not the count's
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0'}
        return tests.get(cc)
    if kind == 'z':  # the instruction sets only Z
        value = flags[1]
        tests = {10: f'{value} == 0', 11: f'{value} != 0'}
        return tests.get(cc)
    if kind == 'carry':  # SETC/CLRC: the carry is known, Z comes from before the block
        carry = flags[1]
        tests = {8: 'true' if carry else 'false', 9: 'false' if carry else 'true'}
        return tests.get(cc)
    if kind == 'result':   # the routine's own answer: the family names the test it is
        value, family = flags[1], flags[2]
        tests = {'carry': {8: value, 9: f'!{value}'},
                 'z': {11: value, 10: f'!{value}'},
                 'ge': {5: value, 4: f'!{value}'},
                 'borrow': {3: value, 2: f'!{value}'}}[family]
        return tests.get(cc)
    return None


def field_rule_programs(programs):
    """Find acyclic rules with no calls, animation, sound or guest stack operations."""
    candidates = {address: row[2] for address, row in programs.items() if row[0] == 'prog' and
                  all(KINDS[step[0]] in FIELD_RULE_OPS for step in row[2])}
    complete = set()
    while True:
        ready = {address for address, body in candidates.items() if address not in complete and
                 all(target in complete for target in jump_targets(body))}
        if not ready:
            return complete
        complete.update(ready)


def carry_expression(flags):
    """The carry a block leaves as a value, when the generator can name it (else None)."""
    if not flags:
        return None
    kind = flags[0]
    if kind == 'carry':
        return 'true' if flags[1] else 'false'
    if kind == 'cmp':
        return f'static_cast<uint32_t>({flags[1]}) < static_cast<uint32_t>({flags[2]})'
    if kind == 'result':
        return flags[1] if flags[2] == 'carry' else None
    return None


def emit_field_block(body, direct_tail, entry_flags=None, entry_carry=None, uses_incoming=None):
    """Keep straight-line values local and publish them before leaving the block. Returns the lines and
    the carry state at the fallthrough exit (an expression, or None when the generator cannot name it)."""
    live_in, modified, lines = set(), set(), []
    last_flags = entry_flags  # the flags a call before the block left, when it answers in the carry
    carry = entry_carry if entry_carry is not None else carry_expression(entry_flags)
    captures = 0  # the answers are captured where the operation computes them (registers are reused later)

    def reg(index):
        if index not in modified:
            live_in.add(index)
        return f'a{index}'

    def commit(indent):
        lines.extend(f'{indent}c->r[A{i}] = a{i};' for i in sorted(modified))

    def immediate(value):
        return f'0x{value:08X}u'

    def address(base, displacement):
        offset = (displacement + 0x8000) % 0x10000 - 0x8000
        if not offset:
            return reg(base)
        return f'{reg(base)} {"+" if offset > 0 else "-"} {immediate(abs(offset))}'

    def exit_lines(op, literal, indent):
        if direct_tail:
            return [indent + ('return true;' if op == 'RETS' else f'return run_move(c, {literal});')]
        if op == 'RETS':
            # A normal exit answers in the carry; the generator names that value, so the caller does
            # not have to read the flag (c->c stays published for the original callers).
            if carry is None and uses_incoming is not None: uses_incoming.append(True)
            return [indent + f'next = {carry if carry is not None else "incoming"};', indent + 'return End::Rets;']
        return [indent + f'next = {literal};', indent + 'return End::Jump;']

    for code, dest, src, field, x, _ in body:
        op = KINDS[code]
        literal = immediate(x)
        if op in ('JCC', 'JUMP', 'RETS'):
            if op == 'JCC':
                direct = direct_condition(last_flags, dest)
                if direct:
                    lines += [f'    if ({direct}) {{', '        hit(p_jcc);']
                else:
                    lines += ['    // the flags come from outside this block (the caller routine)',
                              f'    if (cond(c, {dest})) {{', '        hit(p_jcc);']
                commit('        ')
                lines += exit_lines(op, literal, '        ') + ['    }']
            else:
                if op == 'JUMP':
                    lines.append('    hit(p_jump);')
                commit('    ')
                lines += exit_lines(op, literal, '    ')
            continue
        if op in ('ST', 'STABS'):
            target = address(src, x) if op == 'ST' else literal
            lines.append(f'    store_field(c, {target}, {field}, {reg(dest)});')
            last_flags = None  # the generated store does not model the original's N/Z
            continue
        if op in ('CLRC', 'SETC'):
            lines.append(f'    c->c = {int(op == "SETC")};')
            last_flags = ('carry', op == 'SETC')
            carry = 'true' if op == 'SETC' else 'false'
            continue
        if op in ('CMPI', 'CMP'):
            rhs = literal if op == 'CMPI' else reg(src)
            lhs = reg(dest)
            lines.append(f'    gsp_sub(c, {lhs}, {rhs}, 0);')
            last_flags = ('cmp', lhs, rhs)
            if direct_tail:
                carry = None
            else:
                # Freeze the borrow now: the generator's expression would be recomputed at the exit,
                # after the registers it names can be overwritten by the tail (FFB13190).
                captures += 1
                carry = f'carry_{captures}'
                lines.append(f'    const bool {carry} = static_cast<uint32_t>({lhs}) < static_cast<uint32_t>({rhs});')
            continue
        if op in ('BTSTK', 'BTSTR'):
            bit = str(x & 31) if op == 'BTSTK' else f'({reg(src)} & 31)'
            value = reg(dest)
            lines.append(f'    c->z = !(({value} >> {bit}) & 1);')
            last_flags = ('btst', value, bit)
            continue
        value = f'a{dest}'
        if op in ('LD', 'LDABS', 'MOVI', 'MOVR'):
            if op in ('LD', 'LDABS'):
                target = address(src, x) if op == 'LD' else literal
                expr = f'load_field(c, {target}, {field})'
            else:
                expr = reg(src) if op == 'MOVR' else literal
            lines.extend((f'    {value} = {expr};', f'    set_result_flags(c, {value});'))
            last_flags = ('value', value)
        elif op == 'MOVK':
            lines.append(f'    {value} = {literal};')
            last_flags = None
        elif op == 'CLR':
            lines.extend((f'    {value} = 0;', '    c->z = 1;'))
            last_flags = ('z', value)
        elif op in ('ADDI', 'SUBI', 'SUB', 'INC', 'DEC', 'NEG'):
            reg(dest)
            if op == 'NEG':
                expr = f'gsp_sub(c, 0, {value}, 0)'
                carry_expr = f'{value} != 0'
            else:
                operand = reg(src) if op == 'SUB' else '1' if op in ('INC', 'DEC') else literal
                arithmetic = 'add' if op in ('ADDI', 'INC') else 'sub'
                expr = f'gsp_{arithmetic}(c, {value}, {operand}, 0)'
                if arithmetic == 'sub':
                    carry_expr = f'static_cast<uint32_t>({value}) < static_cast<uint32_t>({operand})'
                else:
                    carry_expr = (f'static_cast<uint32_t>({value}) + static_cast<uint32_t>({operand}) < '
                                  f'static_cast<uint32_t>({value})')
            if not direct_tail:
                # The carry is the add/sub result's; freeze it before the register takes the new value.
                captures += 1
                carry = f'carry_{captures}'
                lines.append(f'    const bool {carry} = {carry_expr};')
            else:
                carry = None
            lines.append(f'    {value} = {expr};')
            last_flags = ('addsub', value)
        elif op in ('SLL', 'SRL', 'SRA', 'RL', 'SLA', 'SLLR', 'SRLR', 'SRAR', 'RLR'):
            reg(dest)
            shift = op.lower()
            count = str(x & 31)
            if op in ('SLLR', 'SRLR', 'SRAR', 'RLR'):
                shift = shift[:-1]
                bits = f'(0u - {reg(src)})' if op in ('SRLR', 'SRAR') else reg(src)
                count = f'{bits} & 31'
            lines.append(f'    {value} = gsp_{shift}(c, {value}, {count});')
            last_flags = ('shift_nz' if op in ('SLA', 'SRA', 'SRAR') else 'shift_z', value)
            if op not in ('SLA', 'SRA', 'SRAR'):
                carry = None  # SLL/SRL/RL set the carry from the shifted-out bit
        elif op in ('AND', 'ANDI', 'ANDNI', 'OR', 'ORI', 'XORI'):
            reg(dest)
            assign = {'AND': '&=', 'ANDI': '&=', 'ANDNI': '&=', 'OR': '|=', 'ORI': '|=', 'XORI': '^='}[op]
            operand = reg(src) if op in ('AND', 'OR') else f'~{literal}' if op == 'ANDNI' else literal
            lines.extend((f'    {value} {assign} {operand};', f'    c->z = {value} == 0;'))
            last_flags = ('z', value)
        elif op == 'ABS':
            reg(dest)
            lines.extend(('    {', f'        const auto before = {value};',
                          '        c->n = static_cast<uint8_t>(before >> 31);',
                          f'        {value} = c->n ? 0u - before : before;',
                          f'        c->z = {value} == 0;', '        c->v = before == 0x80000000u;', '    }'))
            last_flags = None  # ABS sets N from its input and Z from its result: not one value
        elif op == 'LMO':
            input_value = reg(src)
            lines.extend(('    {', f'        const auto before = {input_value};',
                          f'        {value} = move_leading_zeros(before);',
                          '        c->z = before == 0;', '    }'))
            # LMO's Z tests the input. The register still holds it unless the count overwrote it.
            last_flags = ('lmo', input_value) if src != dest else None
        else:
            raise ValueError(f'unsupported field rule operation {op}')
        modified.add(dest)
    if body[-1][0] not in (K['RETS'], K['JUMP']):
        commit('    ')
    locals_ = []
    for i in sorted(live_in | modified):
        if i in live_in:
            qualifier = '' if i in modified else 'const '
            locals_.append(f'    {qualifier}auto a{i} = c->r[A{i}];')
        else:
            locals_.append(f'    uint32_t a{i};')
    return [*locals_, *lines], carry


def emit_field_rule(name, body):
    return '\n'.join([f'bool {name}(gsp_t *c)', '{', *emit_field_block(body, direct_tail=True)[0], '}'])


MOVE_EFFECTS = {'CALL', 'ANIM', 'SOUND', 'SETMODE', 'CLIMB_COMMENT', 'JUMP_COMMENT', 'BUTTON_ACTION', 'WAIT_ANIMATION',
                'PUSH1', 'PULL1', 'PUSHM', 'PULLM', 'ROUND_AWARD', 'HOLD_REVERSAL', 'ATTACH_PUPPET',
                'RESTART_HIT_ANIMATION', 'CHECK_LINKED_HEALTH'}


# Keep the address-based entry points for runtime-selected calls in the same
# order as the original dispatcher. The first group takes precedence over a
# generated program; the void routines only apply when there is no program.
FRAMED_CALLS = {
    'adjust_health': 'adjust_health',
    'change_anim2': 'change_anim2',
    'create_impact3': 'request_impact<ImpactKind::fire_punch>',
    'hit_nearest': 'pin_nearest',
    'pal_getf': 'get_foreground_palette',
    'triple_sound': 'play_sound_effect',
    'set_raisearm_bit': 'mark_raised_arm',
    'CALL_SETUP': 'move_comment<MoveComment::setup>',
    'BLOCK_WOOSH': 'play_block_woosh',
    'round_award': 'add_round_icons',
    'change_anim1a': 'change_anim1a',
    'change_wrestler': 'replace_wrestler',
    'create_bucket_salt': 'request_salt_bucket',
    'hit_puppet_even_if_dead': 'react_puppet_even_if_dead',
    'DO_REVERSAL_MESS': 'show_hold_reversal',
}

OWN_FRAME_CALLS = {
    'rope_command': 'send_move_rope_command',
    'execute_walk': 'walk_move',
    'bounce_off_ropes': 'bounce_move',
    'climb_turnbuckle': 'attempt_move_turnbuckle',
    'bozo_check': 'check_move_hold_reversal',
    'FIND_AND_KILL_ENDLESS': 'stop_generated_endless_sound',
    'drone_change_back': 'restore_human_control',
    'DO_REVERSAL': 'announce_hold_reversal',
    'RNDPER': 'roll_move_chance',
    'is_8_on_1': 'check_move_eight_on_one',
}

VOID_CALLS = {
    'set_wrestler_xflip': 'set_wrestler_xflip',
    'get_health': 'get_health',
    'get_opp_plyrmode': 'get_opp_plyrmode',
    'get_opp_process': 'get_opp_process',
    'get_punch_dtime': 'get_punch_dtime',
    'get_powerp_dtime': 'get_powerp_dtime',
    'get_powerk_dtime': 'get_powerk_dtime',
    'ck_ignore': 'ck_ignore',
    'ck_teammate_pin': 'ck_teammate_pin',
    'raisearm_check': 'raisearm_check',
    'can_pin': 'can_pin',
    'set_target_offsets': 'set_target_offsets',
    'tgt_ground': 'tgt_ground',
    'CHECK_COMBO_GO': 'check_combo_meter',
    'keep_attached': 'keep_attached',
}

# These leaf adapters publish the original scratch registers and flags without
# looking at the caller's stack. Keep their priority after generated programs.
UNFRAMED_MOVE_LEAVES = {'get_opp_plyrmode', 'get_opp_process', 'ck_ignore', 'keep_attached',
                       'get_health', 'CHECK_COMBO_GO', 'can_pin'}


def move_call_targets(asm, programs, local_flows):
    before_program = {name: f'call_cpp<{routine}>' for name, routine in FRAMED_CALLS.items()} | OWN_FRAME_CALLS
    after_program = {}
    for name, routine in VOID_CALLS.items():
        adapter = 'call_move_without_frame' if name in UNFRAMED_MOVE_LEAVES else 'call_move_leaf'
        after_program[name] = f'{adapter}<{routine}>'
    names = before_program.keys() | after_program.keys()
    addresses = {}
    # Machine::init keeps the first occurrence in the sorted symbols.txt.
    for address, name, _ in xasm.symbols(asm):
        if name in names:
            addresses.setdefault(name, address)
    direct = {}
    for name, routine in before_program.items():
        direct.setdefault(addresses[name], routine)
    for address, handler in local_flows.items():
        direct.setdefault(address, f'call_local_move<{handler}>')
    for name, routine in after_program.items():
        address = addresses[name]
        if address not in programs:
            direct.setdefault(address, routine)
    return direct, before_program, after_program


def emit_move_call_bindings(before_program, after_program):
    lines = ['struct MoveCallBindings {']
    for name in (*before_program, *after_program):
        lines.append(f'    uint32_t address_{name};')
    lines.extend(['', '    void bind(const Symbols &s)', '    {'])
    for name in (*before_program, *after_program):
        lines.append(f'        address_{name} = s("{name}");')
    lines.extend(['    }', ''])
    for stage, routines in [('before_program', before_program), ('after_program', after_program)]:
        lines.extend([f'    std::optional<bool> {stage}(gsp_t *c, uint32_t address) const', '    {'])
        for name, routine in routines.items():
            lines.append(f'        if (address == address_{name}) return {routine}(c);')
        lines.extend(['        return std::nullopt;', '    }', ''])
    return '\n'.join([*lines[:-1], '};', 'MoveCallBindings move_calls;', ''])


# Leaves whose game answer the flow's next test reads. The key is the emitted call target; the value is the
# local that holds the answer and the flag family it replaces. Each routine returns the answer, and its
# continuation stays a separate bool, so the flow reads the game result instead of the virtual CPU flag.
# The families name the routine's own test, not the caller's branch: a local handler answers in the carry
# ('alternative': the normal exits clear it, the alternative branches reach the shared SETC rule),
# keep_attached and get_health in Z, the combo meter is the signed GE, and the roll succeeds when its
# subtraction has no borrow and is not zero.
RESULT_LEAVES = {
    'call_cpp<play_sound_effect>': ('sound_effect', 'carry'),
    'walk_move': ('walk_carry', 'carry'),
    'call_cpp<get_foreground_palette>': ('palette_carry', 'carry'),
    'call_cpp<move_comment<MoveComment::setup>>': ('comment_carry', 'carry'),
    'call_move_leaf<set_wrestler_xflip>': ('xflip_carry', 'carry'),
    'call_cpp<request_salt_bucket>': ('salt_carry', 'carry'),
    'call_cpp<request_impact<ImpactKind::fire_punch>>': ('impact_carry', 'carry'),
    'call_cpp<change_anim1a>': ('animation_start', 'carry'),
    'call_move_leaf<set_target_offsets>': ('target_offsets', 'carry'),
    'restore_human_control': ('human_control', 'carry'),
    'call_move_leaf<ck_teammate_pin>': ('teammate_pinned', 'carry'),
    'call_move_leaf<raisearm_check>': ('raise_arm', 'carry'),
    'call_move_without_frame<can_pin>': ('pin_queued', 'carry'),
    'call_move_without_frame<ck_ignore>': ('ignored', 'carry'),
    'call_move_without_frame<keep_attached>': ('still_attached', 'z'),
    'call_move_without_frame<get_health>': ('has_health', 'z'),
    'call_move_without_frame<check_combo_meter>': ('reached', 'ge'),
    'check_move_hold_reversal': ('reversed', 'carry'),
    'attempt_move_turnbuckle': ('climbing', 'carry'),
    'roll_move_chance': ('success', 'borrow'),
    'check_move_eight_on_one': ('eight_on_one', 'carry'),
}
# The condition codes each family is the answer of; the complementary code is its negation.
RESULT_CCS = {'carry': (8, 9), 'z': (10, 11), 'ge': (4, 5), 'borrow': (2, 3)}
LOCAL_CALL = 'call_local_move<'


def call_result(step, next_step, call_targets):
    """The local and flag family of a call's game answer, or None when the next test does not read it."""
    if KINDS[step[0]] != 'CALL' or not next_step or KINDS[next_step[0]] != 'JCC':
        return None
    target = call_targets.get(step[4], '')
    result = ('alternative', 'carry') if target.startswith(LOCAL_CALL) else RESULT_LEAVES.get(target)
    if not result or next_step[1] not in RESULT_CCS[result[1]]:
        return None
    return result


def emit_move_effect(step, call_targets, result=None):
    code, reg, _, field, x, y = step
    op = KINDS[code]
    first, second = f'0x{x:08X}u', f'0x{y:08X}u'
    if op == 'CALL':
        if x not in call_targets:
            raise ValueError(f'move call has no C++ entry for {x:08X}')
        target = call_targets[x]
        if result:
            variable, _ = result
            # The health pair: the Z answer the caller's test reads and the address addition's carry.
            if target == 'call_move_without_frame<get_health>':
                return [f'    bool {variable};', f'    bool {variable}_carry;',
                        f'    if (!get_health_both(c, {variable}, {variable}_carry)) return End::Stopped;']
            # The answer variants: when the original goes through call_cpp, keep its frame (the return
            # word is visible to the sound-board and diagnostic interfaces).
            emitter = {'call_cpp<play_sound_effect>': 'play_sound_effect_answer',
                       'call_cpp<change_anim1a>': 'change_anim1a_answer',
                       'walk_move': 'walk_move_answer',
                       'call_move_leaf<set_wrestler_xflip>': 'set_wrestler_xflip_answer',
                       'call_cpp<request_salt_bucket>': 'request_salt_bucket_answer',
                       'call_cpp<get_foreground_palette>': 'get_foreground_palette_answer'}.get(target, target)
            if target.startswith('call_cpp<request_impact<'):
                kind = target[len('call_cpp<request_impact<'):-2]
                return [f'    bool {variable};', '    hit(p_call);',
                        f'    if (!call_cpp<request_impact_answer>(c, {{}}, 1, {kind}, std::ref({variable}))) '
                        'return End::Stopped;']
            if target.startswith('call_cpp<move_comment<'):
                kind = target[len('call_cpp<move_comment<'):-2]
                return [f'    bool {variable};', '    hit(p_call);',
                        f'    if (!call_cpp<move_comment_answer>(c, {{}}, 1, {kind}, std::ref({variable}))) '
                        'return End::Stopped;']
            if target.startswith('call_cpp<'):
                return [f'    bool {variable};', '    hit(p_call);',
                        f'    if (!call_cpp<{emitter}>(c, {{}}, 1, std::ref({variable}))) return End::Stopped;']
            return [f'    bool {variable};', '    hit(p_call);',
                    f'    if (!{emitter}(c, {variable})) return End::Stopped;']
        return ['    hit(p_call);', f'    if (!{target}(c)) return End::Stopped;']
    if op in ('CLIMB_COMMENT', 'JUMP_COMMENT'):
        kind = 'climb' if op == 'CLIMB_COMMENT' else 'jump'
        return [f'    if (!request_rope_comment(c, c->r[A13], RopeComment::{kind})) return End::Stopped;']
    if op == 'ANIM':
        restart = 'true' if field else 'false'
        return [f'    if (!start_move_animation(c, {{{first}, {second}, {restart}}}, leap_height)) return End::Stopped;']
    if op == 'SOUND':
        return [f'    if (!play_move_cue(c, {{{x}, {y}}}, leap_height)) {{',
                '        publish_leap_height(c, leap_height);', '        return End::Stopped;', '    }']
    if op == 'SETMODE':
        return [f'    set_move_mode(c, {first});']
    if op == 'BUTTON_ACTION':
        return ['    hit(p_call);', f'    if (!select_button_action(c, {first}, {second})) return End::Stopped;']
    if op == 'WAIT_ANIMATION':
        return ['    if (!continue_waiting_move(c)) return End::Stopped;']
    if op == 'ROUND_AWARD':
        return [f'    if (!award_round_for_move(c, {first})) return End::Stopped;']
    if op == 'HOLD_REVERSAL':
        return ['    if (!announce_move_reversal(c)) return End::Stopped;']
    if op == 'ATTACH_PUPPET':
        return ['    if (!attach_move_puppet(c)) return End::Stopped;']
    if op == 'RESTART_HIT_ANIMATION':
        return [f'    if (!restart_move_hit_animation(c, {first})) return End::Stopped;']
    if op == 'CHECK_LINKED_HEALTH':
        return ['    check_move_link_health(c);']
    if op == 'PUSH1':
        return [f'    gsp_push(c, c->r[A{reg}]);']
    if op == 'PULL1':
        return [f'    set_result_flags(c, c->r[A{reg}] = gsp_pop(c));']
    if op == 'PUSHM':
        return [f'    gsp_push(c, c->r[A{i}]);' for i in range(15) if x >> i & 1]
    if op == 'PULLM':
        return [f'    c->r[A{i}] = gsp_pop(c);' for i in reversed(range(15)) if x >> i & 1]
    raise ValueError(f'unsupported move effect {op}')


# Effects whose C++ helper leaves the carry untouched (verified by a transitive source scan: their whole
# closure has no C write and no add/sub/shift). The rest answer in a way the generator cannot name yet:
# the announcer comment runs the voice queue (it changes C), animation and sound do too, button actions
# answer through the selected action (handled separately). Those fall back to the flag read at the exit.
EFFECT_KEEPS_CARRY = {'PUSH1', 'PUSHM', 'PULL1', 'PULLM'}


def emit_move_flow(name, body, call_targets=None):
    """Lower the remaining programs to C++ statements and explicit effect calls."""
    if not body or body[-1][0] not in (K['RETS'], K['JUMP']):
        raise ValueError(f'move flow {name} has no explicit exit')
    call_targets = call_targets or {}
    # A normal exit answers in `next` too: the value the caller reads instead of the carry.
    tail = '&next'
    lines = ['{']
    if any(step[0] in (K['ANIM'], K['SOUND']) for step in body):
        lines.append('    LeapHeight leap_height;')
    pending_height = False
    pending_flags = None  # the flags a leaf call left for the block that follows it
    carry = None  # the carry entering the flow; the caller's value, so nothing to name at codegen
    handoff = False  # the answer crosses a block boundary: keep it in the function-scope variable
    button_vars = []
    sound_vars = []
    anim_vars = []
    mode_vars = []
    comment_vars = []
    wait_vars = []
    attach_vars = []
    health_vars = []
    incoming_used = []
    first = 0
    while first < len(body):
        op = KINDS[body[first][0]]
        if pending_height and op != 'SOUND':
            lines.append('    publish_leap_height(c, leap_height);')
            pending_height = False
        if op in MOVE_EFFECTS:
            next_step = body[first + 1] if first + 1 < len(body) else None
            result = call_result(body[first], next_step, call_targets)
            if op == 'BUTTON_ACTION':
                # The selected action changes the carry: its answer is the flow's answer from here on.
                x, y = body[first][4], body[first][5]
                var = f'button_answer{len(button_vars) + 1}'
                button_vars.append(var)
                lines.append('    hit(p_call);')
                lines.append(f'    if (!select_button_action(c, 0x{x:08X}u, 0x{y:08X}u, {var})) '
                             'return End::Stopped;')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'SOUND':
                # The sound's answer is allocation.accepted (or the previous carry for a zero fallback).
                x, y = body[first][4], body[first][5]
                var = f'sound_answer{len(sound_vars) + 1}'
                sound_vars.append(var)
                lines.append(f'    if (!play_move_cue(c, {{{x}, {y}}}, leap_height, {var})) {{')
                lines.append('        publish_leap_height(c, leap_height);')
                lines.append('        return End::Stopped;')
                lines.append('    }')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'ANIM':
                # The animation's answer is the frame's computed bit (or the command handler's flag).
                x, y, restart = body[first][4], body[first][5], body[first][3]
                var = f'anim_answer{len(anim_vars) + 1}'
                anim_vars.append(var)
                lines.append(f'    if (!start_move_animation(c, {{0x{x:08X}u, 0x{y:08X}u, '
                             f'{"true" if restart else "false"}}}, leap_height, {var})) return End::Stopped;')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'SETMODE':
                # SETMODE's comparison is the last flag write: its borrow is the answer.
                x = body[first][4]
                var = f'mode_answer{len(mode_vars) + 1}'
                mode_vars.append(var)
                lines.append(f'    set_move_mode(c, 0x{x:08X}u, {var});')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op in ('CLIMB_COMMENT', 'JUMP_COMMENT'):
                # The speech queue's answer is the carry the silent request leaves.
                kind = 'climb' if op == 'CLIMB_COMMENT' else 'jump'
                var = f'comment_answer{len(comment_vars) + 1}'
                comment_vars.append(var)
                lines.append(f'    if (!request_rope_comment(c, c->r[A13], RopeComment::{kind}, {var})) '
                             'return End::Stopped;')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'WAIT_ANIMATION':
                # The resumed animation (or its handler) answers.
                var = f'wait_answer{len(wait_vars) + 1}'
                wait_vars.append(var)
                lines.append(f'    if (!continue_waiting_move(c, {var})) return End::Stopped;')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'CHECK_LINKED_HEALTH':
                var = f'health_answer{len(health_vars) + 1}'
                health_vars.append(var)
                lines.append(f'    const bool {var} = check_move_link_health_answer(c);')
                carry = var
                pending_flags = ('result', var, 'carry')
            elif op == 'ATTACH_PUPPET':
                var = f'attach_answer{len(attach_vars) + 1}'
                attach_vars.append(var)
                lines.append(f'    if (!attach_move_puppet_answer(c, {var})) return End::Stopped;')
                carry = var
                pending_flags = ('result', var, 'carry')
            else:
                if op == 'CALL':
                    target = call_targets.get(body[first][4], '')
                    family = ('alternative', 'carry') if target.startswith(LOCAL_CALL) else RESULT_LEAVES.get(target)
                    consumed = result
                    if target == 'call_move_without_frame<get_health>':
                        # The pair: the Z test the caller reads and the address addition's carry.
                        var = consumed[0] if consumed else f'has_health_{first}'
                        answer = (var, 'z')
                        lines.extend(emit_move_effect(body[first], call_targets, answer))
                        carry = f'{var}_carry'
                        pending_flags = ('result', var, 'z')
                    elif family and family[1] == 'carry':
                        # The call's returned bool is its carry answer: name it even when no JCC follows.
                        var = consumed[0] if consumed else f'{family[0]}_{first}'
                        answer = (var, 'carry')
                        lines.extend(emit_move_effect(body[first], call_targets, answer))
                        carry = var
                        pending_flags = ('result', var, 'carry')
                    else:
                        lines.extend(emit_move_effect(body[first], call_targets, consumed))
                        carry = None
                        pending_flags = ('result', *consumed) if consumed else None
                else:
                    lines.extend(emit_move_effect(body[first], call_targets, result))
                    if op not in EFFECT_KEEPS_CARRY:
                        carry = None
                    pending_flags = ('result', *result) if result else None
            pending_height |= op == 'ANIM'
            first += 1
        else:
            last = first + 1
            while last < len(body) and KINDS[body[last][0]] not in MOVE_EFFECTS:
                last += 1
            block, carry = emit_field_block(body[first:last], direct_tail=False, entry_flags=pending_flags, uses_incoming=incoming_used,
                                            entry_carry=carry)
            pending_flags = None
            if last != len(body) and carry is not None:
                # The next block is emitted in its own scope: hand the answer over by value.
                block.append(f'    flow_carry = {carry};')
                carry = 'flow_carry'
                handoff = True
            if first == 0 and last == len(body):
                lines.extend(block)
            else:
                lines += ['    {', *('    ' + line for line in block), '    }']
            first = last
    for var in reversed(button_vars + sound_vars + anim_vars + mode_vars + comment_vars + wait_vars + attach_vars):
        lines.insert(1, f'    bool {var} = false;')
    if handoff:
        lines.insert(1, '    bool flow_carry = false;')
    context = '*c' if any(re.search(r'\bc\b', line) for line in lines) else '*'
    if incoming_used:
        body = '\n'.join([f'End {name}_body(gsp_t {context}, uint32_t {tail}, bool incoming)', *lines, '}'])
        wrapper = f'End {name}(gsp_t {context}, uint32_t &next) {{ return {name}_body(c, next, c->c != 0); }}'
        return body + '\n\n' + wrapper
    return '\n'.join([f'End {name}(gsp_t {context}, uint32_t {tail})', *lines, '}'])


def pointer_table(mod, label):
    for st in mod.stmts[label.idx + 1:]:
        if st.kind != 'data' or st.arg[0] != '.long':
            break
        yield from (mod.eval_expr(operand, st.idx) & 0xffffffff for operand in st.arg[1])


def button_tables(asm):
    """Read the named button tables, indexed by five input bits."""
    tables = {}
    for mod in asm.modules:
        if mod.name.upper() not in MODULES:
            continue
        for name, label in mod.labels.items():
            if not name.endswith('#action_table'):
                continue
            tables[mod.label_value(name)] = list(pointer_table(mod, label))
    return tables


FIGHTER_MODE_ACTIONS = (
    'generated', 'idle', 'attached', 'waiting_for_animation', 'master', 'block',
    'bouncing', 'puppet', 'in_air', 'dead',
)


def control_pointer_table(mod, entry, field, table_suffix):
    """Read the table used by the source entry's indexed call."""
    code = Code(mod)
    start = code.index[mod.label_value(entry)]
    for i in range(start, start + 40):
        if (code.is_(i, 'move', f'*a13({field})', 'a0') and code.is_(i + 1, 'sll', '5', 'a0')
                and code.is_(i + 2, 'addi') and code.at(i + 2)[1][0].endswith(table_suffix)
                and code.at(i + 2)[1][1:] == ['a0'] and code.is_(i + 3, 'move', '*a0', 'a0', 'l')
                and code.is_(i + 4, 'call', 'a0')):
            label = code.at(i + 2)[2][0]
            address = code.target(i + 2)
            slots = tuple(pointer_table(mod, mod.labels[label]))
            if slots and address + 32 * (len(slots) - 1) < 1 << 32:
                return address, slots
            break
    raise ValueError(f'{mod.name}: cannot verify the table for {entry}')


def fighter_mode_rows(asm, programs):
    modules = {mod.name.upper(): mod for mod in asm.modules}
    _, roster = control_pointer_table(modules['WRESTLE'], 'move_wrestler', 'wrestlernum', '#code_addr')
    if len(roster) != 9 or roster[7] or set(roster) != {
            0, *(modules[name].label_value('move_' + name.lower()) for name in MODULES)}:
        raise ValueError('unexpected fighter control roster')

    doink = modules['DOINK']
    shared = {doink.label_value('mode_' + name): action
              for name, action in [('puppet', 'puppet'), ('inair2', 'in_air'), ('dead', 'dead')]}
    for name in MODULES:
        mod = modules[name]
        entry = 'move_' + name.lower()
        move = mod.label_value(entry)
        table, slots = control_pointer_table(mod, entry, 'plyrmode', '#mode_table')
        if len(slots) != 26:
            raise ValueError(f'{mod.name}: unexpected number of fighter modes')
        if slots[mod.eval_expr('MODE_NORMAL', 0)] != mod.label_value('mode_normal'):
            raise ValueError(f'{mod.name}: normal mode differs from the block release target')
        hand = shared | {mod.label_value('mode_' + name): action
                         for name, action in [('attached', 'attached'), ('waitanim', 'waiting_for_animation'),
                                              ('master', 'master'), ('block', 'block'), ('bouncing', 'bouncing')]}
        code = Code(mod)
        routes = []
        for target in slots:
            if target in hand:
                action = hand[target]
            elif target in code.index and code.is_(code.index[target], 'rets') and not code.at(code.index[target])[1]:
                action = 'idle'
            elif target in programs:
                action = 'generated'
            else:
                raise ValueError(f'{mod.name}: no C++ fighter mode for {target:08X}')
            routes.append((target, action))
        yield roster.index(move), move, table, routes


def block_action_rows(asm, programs, buttons):
    """Verify the handwritten block handler's two actions against every fighter's table."""
    for mod in asm.modules:
        if mod.name.upper() not in MODULES:
            continue
        mode = mod.label_value('mode_block')
        normal = mod.label_value('mode_normal')
        if normal not in programs:
            raise ValueError(f'{mod.name}: block release has no generated normal-mode handler')
        code = Code(mod)
        start, end = (code.index[mod.label_value(name)] for name in ('mode_block', 'mode_dizzy'))
        lookups = [i for i in range(start + 1, end - 2) if
                   code.is_(i - 1, 'sll', '5', 'a0') and code.is_(i, 'addi') and
                   code.at(i)[1][-1] == 'a0' and
                   code.is_(i + 1, 'move', '*a0', 'a0', 'l') and code.is_(i + 2, 'call', 'a0')]
        if len(lookups) != 1:
            raise ValueError(f'{mod.name}: expected one button lookup in block mode')
        table = code.target(lookups[0])
        table_label = next(name for name, label in mod.labels.items()
                           if label.sect == '.text' and name.endswith('#action_table') and
                           mod.label_value(name) == table)
        scope = table_label.removesuffix('#action_table')
        idle = mod.label_value(scope + '#z')
        push = mod.label_value(scope + '#punchblock')
        targets = buttons[table]
        if len(targets) != 32 or set(targets) != {idle, push}:
            raise ValueError(f'{mod.name}: block table has an unsupported action')
        mask = sum(1 << index for index, target in enumerate(targets) if target == push)
        yield mode, idle, push, mask


def verify_move_tails(asm, programs):
    """Fail generation if a shipped tail would need the legacy dispatcher."""
    extra_tails = {address for address, name, _ in xasm.symbols(asm)
                   if name in ('__blk576#usea0', '__blk592#end0')}
    for address, row in programs.items():
        targets = (jump_targets(row[2]) if row[0] == 'prog' else
                   (target for entry in row[2] for target in entry[3:5] if target))
        for target in targets:
            if target not in programs and target not in extra_tails:
                raise ValueError(f'move {address:08X}: no C++ tail for {target:08X}')


def indirect_actions(body, buttons, code_addr):
    """Replace complete button lookups and wait-animation loads."""
    result = []
    for step in body:
        if step[0] != K['CALLR']:
            result.append(step)
            continue
        if step == (K['CALLR'], 0, 0, 0, 0, 0):
            if result[-1:] == [(K['LD'], 0, 13, 1, code_addr, 0)]:
                result[-1:] = [(K['WAIT_ANIMATION'], 0, 0, 0, 0, 0)]
                continue
            if len(result) >= 3:
                base = result[-2][4]
                lookup = [(K['SLL'], 0, 0, 0, 5, 0), (K['ADDI'], 0, 0, 0, base, 0), (K['LD'], 0, 0, 1, 0, 0)]
                if result[-3:] == lookup and base in buttons:
                    result[-3:] = [(K['BUTTON_ACTION'], 0, 0, 0, base, 0)]
                    continue
        raise ValueError(f'unresolved move CALLR: {result[-3:]}, {step}')
    return result


def header(asm, native_fields=None, native_flows=None):
    found = find(asm)
    public = set(found)
    secret, table_entries = secret_programs(asm)
    public.update(table_entries)
    found.update(secret)
    lines = ['// generated by tools/xlat/xmoves.py from the wrestler modules - do not edit', '#pragma once', '#include <functional>', '']
    entries, chains, progs = [], [], []
    playbacks, cues = [], []
    playback_indices = {}
    field_rules = field_rule_programs(found)
    field_handlers = {}
    flow_handlers = {}
    local_flows = {}
    symbols = move_symbols(asm)
    shared_actions = {symbols[name]: handler for name, handler in SHARED_ACTIONS.items() if name in symbols}
    fighter = next(mod for mod in asm.modules if mod.name.upper() == 'BAM')
    flags = {(fighter.eval_expr(field, 0), fighter.eval_expr(mask, 0)): f'P::{field}, eq::{ns}::{mask}'
             for field, ns, mask in [('ANIMODE', 'anim', 'MODE_STATUS'), ('OBJ_CONTROL', 'display', 'M_FLIPH')]}
    velocities = {fighter.eval_expr(field, 0): f'P::{field}' for field in ('OBJ_XVEL', 'OBJ_ZVEL')}
    loop_fields = tuple(fighter.eval_expr(name, 0) for name in ('USR_VAR1', 'ANIMODE', 'MODE_STATUS'))
    code_addr = fighter.eval_expr('CODE_ADDR', 0)
    buttons = button_tables(asm)
    button_entries, button_offsets = [], {}
    for a in sorted(found):
        f = found[a]
        if f[0] == 'chain':
            first = len(entries)
            for mode, dx, dz, less, more in f[2]:
                if dx is None:
                    entries.append(f'{{0x{mode:X}u, true, 0, 0, 0x{less:08X}u, 0}}')
                else:
                    entries.append(f'{{0x{mode:X}u, false, 0x{dx:X}u, 0x{dz:X}u, 0x{less:08X}u, 0x{more:08X}u}}')
            chains.append(f'{{0x{a:08X}u, {f[1]}, {first}, {len(f[2])}, 0x{f[3]:08X}u}}')
        else:
            body = f[2]
            if len(body) == 2 and body[0][0] == K['CALL'] and body[1][0] == K['RETS']:
                handler = shared_actions.get(body[0][4])
            else:
                handler = (wrestler_field_action(body, flags, velocities) or
                           animation_loop_action(body, found, *loop_fields))
            if handler:
                progs.append(f'{{0x{a:08X}u, {f[1]}, {str(a in public).lower()}, -1, {handler}}}')
                continue
            playback = move_playback(body)
            if playback is not None:
                mode, animation, before_animation, sounds = playback
                mode_value = 'std::nullopt' if mode is None else f'0x{mode:X}u'
                animation_value = 'std::nullopt'
                if animation is not None:
                    restart, forward, reverse = animation
                    animation_value = f'MoveAnimation{{0x{forward:08X}u, 0x{reverse:08X}u, {str(bool(restart)).lower()}}}'
                key = (mode, animation, before_animation, tuple(sounds))
                if key not in playback_indices:
                    playback_indices[key] = len(playbacks)
                    playbacks.append(f'{{{mode_value}, {animation_value}, {len(cues)}, {before_animation}, {len(sounds)}}}')
                    cues.extend(f'{{{wrestler}, {slot}}}' for wrestler, slot in sounds)
                progs.append(f'{{0x{a:08X}u, {f[1]}, {str(a in public).lower()}, {playback_indices[key]}}}')
                continue
            if a in field_rules:
                key = tuple(body)
                if key not in field_handlers:
                    handler = f'move_fields_{a:08X}'
                    field_handlers[key] = handler
                    lines.extend((emit_field_rule(handler, body), ''))
                handler = field_handlers[key]
                if native_fields is not None:
                    native_fields[a] = (handler, body)
                progs.append(f'{{0x{a:08X}u, {f[1]}, {str(a in public).lower()}, -1, {handler}}}')
                continue
            lowered = []
            for k, r, s, fld, x, y in indirect_actions(body, buttons, code_addr):
                if k == K['BUTTON_ACTION']:
                    if x not in button_offsets:
                        targets = buttons[x]
                        if len(targets) != 32 or any(target not in found for target in targets):
                            raise ValueError(f'button table {x:08X}: expected 32 generated move targets')
                        button_offsets[x] = len(button_entries)
                        button_entries.extend(targets)
                    y = button_offsets[x]
                lowered.append((k, r, s, fld, x, y))
            key = tuple(lowered)
            if key not in flow_handlers:
                handler = f'move_flow_{a:08X}'
                flow_handlers[key] = handler
            handler = flow_handlers[key]
            local_flows[a] = handler
            if native_flows is not None:
                native_flows[a] = (handler, lowered)
            progs.append(f'{{0x{a:08X}u, {f[1]}, {str(a in public).lower()}, -1, nullptr, {handler}}}')
    call_targets, before_program, after_program = move_call_targets(asm, found, local_flows)
    verify_move_tails(asm, found)
    lines.append(emit_move_call_bindings(before_program, after_program))
    local_calls = {call_targets[x] for body in flow_handlers for k, _, _, _, x, _ in body
                   if k == K['CALL'] and x in local_flows and call_targets[x].startswith('call_local_move<')}
    lines.extend(f'End {target.removeprefix("call_local_move<").removesuffix(">")}(gsp_t *c, uint32_t &next);'
                 for target in sorted(local_calls))
    lines.append('')
    for body, handler in flow_handlers.items():
        lines.extend((emit_move_flow(handler, body, call_targets), ''))
    lines.append('const JEntry kJEntries[] = {\n    ' + ',\n    '.join(entries) + '};')
    lines.append('const Chain kChains[] = {\n    ' + ',\n    '.join(chains) + '};')
    lines.append('const MoveSound kMoveSounds[] = {\n    ' + ',\n    '.join(cues) + '};')
    lines.append('const MovePlayback kMovePlaybacks[] = {\n    ' + ',\n    '.join(playbacks) + '};')
    lines.append('const uint32_t kButtonActions[] = {\n    ' + ',\n    '.join(f'0x{v:08X}u' for v in button_entries) + '};')
    block_rows = (', '.join(f'0x{value:08X}u' for value in row) for row in block_action_rows(asm, found, buttons))
    lines.append('constexpr BlockActions kBlockActions[] = {\n    ' + ',\n    '.join('{' + row + '}' for row in block_rows) + '};')
    mode_rows = []
    for fighter, move, table, routes in fighter_mode_rows(asm, found):
        entries = ',\n        '.join(f'{{0x{address:08X}u, FighterModeAction::{action}}}' for address, action in routes)
        mode_rows.append(f'{{{fighter}, 0x{move:08X}u, 0x{table:08X}u, ' + '{{\n        ' + entries + '\n    }}}')
    lines.append('constexpr FighterModeRoutes kFighterModeRoutes[] = {\n    ' + ',\n    '.join(mode_rows) + '};')
    lines.append('const Prog kProgs[] = {\n    ' + ',\n    '.join(progs) + '};')
    return '\n'.join(lines) + '\n', public


def main(argv):
    extras = argv[argv.index('--extras') + 1] if '--extras' in argv else os.path.join(xasm.ROOT, 'tools', 'xlat',
                                                                                      'fixes.txt')
    asm = xasm.assemble(extras=extras)
    found = find(asm)
    for w, name in enumerate(MODULES):
        ch = [f for f in found.values() if f[1] == w and f[0] == 'chain']
        pr = [f for f in found.values() if f[1] == w and f[0] == 'prog']
        print(f'{name:6} chains {len(ch):3} (entries {sum(len(f[2]) for f in ch):4}) moves {len(pr):4} '
              f'(steps {sum(len(f[2]) for f in pr):5})')
    # chain targets that are neither
    miss = {}
    for f in found.values():
        if f[0] == 'chain':
            for e in f[2]:
                for t in e[3:5]:
                    if t and t not in found:
                        miss[t] = MODULES[f[1]]
    print('chain targets left to the original:', len(miss))
    if '--emit' in argv:
        text, _ = header(asm)
        open(argv[argv.index('--emit') + 1], 'w').write(text)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
