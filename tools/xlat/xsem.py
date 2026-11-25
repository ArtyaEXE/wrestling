"""Instruction semantics for the code generator: one TMS34010 instruction -> C statements on the runtime's gsp_t.

emit(ins, ctx) -> (code, ends): code is the C for the instruction; ends is True when control never falls through
(unconditional jumps, returns, traps).

ctx: value(text) -> int (the operand's value), pc, next_pc, local(addr) -> label name when addr is an entry of this
module (a goto), else None.
"""
import re

import xisa

U32 = 0xFFFFFFFF


def R(text):
    r = xisa.reg(text)
    if r is None:
        raise ValueError(f'not a register: {text}')
    f, n = r
    return 15 if f == 'sp' else (16 + n if f == 'b' else n)


def r(i):
    return f'c->r[{i}]'


def h(v):
    return f'0x{v & U32:08X}u'


COND = {
    0: None, 1: '(!c->n && !c->z)', 2: '(c->c || c->z)', 3: '(!c->c && !c->z)', 4: '(c->n ^ c->v)',
    5: '!(c->n ^ c->v)', 6: '((c->n ^ c->v) || c->z)', 7: '(!(c->n ^ c->v) && !c->z)', 8: 'c->c', 9: '!c->c',
    10: 'c->z', 11: '!c->z', 12: 'c->v', 13: '!c->v', 14: 'c->n', 15: '!c->n',
}


def field(ops, i):
    if len(ops) > i:
        f = ops[i].strip().upper()
        if f in ('L', '1'):
            return 1
        if f in ('W', '0'):
            return 0
        raise ValueError(f'bad field {ops[i]}')
    return 0


def go(ctx, target):
    """Control to target: a goto inside the module, else through the dispatcher."""
    lab = ctx.local(target)
    if lab:
        return f'goto {lab};'
    return f'{{ c->pc = {h(target)}; return; }}'


def addr_of(ctx, o):
    """C expression of an operand's memory address (and pre/post side effects) -> (pre, addr, post)."""
    kind = o[0]
    if kind == 'abs':
        return '', h(ctx.value(o[1])), ''
    rn = R(xisa_reg_text(o[1]))
    if kind == 'ind':
        return '', r(rn), ''
    if kind == 'disp':
        d = ctx.value(o[2]) & 0xFFFF
        d = d - 0x10000 if d & 0x8000 else d
        return '', f'({r(rn)} + {h(d)})', ''
    raise ValueError(kind)


def xisa_reg_text(rr):
    f, n = rr
    return 'sp' if f == 'sp' else f'{f}{n}'


def emit(ins, ctx):
    m, ops = ins
    m = m.lower()
    n = len(ops)
    V = ctx.value

    def RD(i):
        return R(ops[i])

    # ---- moves
    if m in ('move', 'movb'):
        return move(m == 'movb', ops, ctx), False
    if m == 'movi':
        d = RD(1)
        return f'{r(d)} = {h(V(ops[0]))}; GSP_NZ(c, {r(d)}); c->v = 0;', False
    if m == 'movk':
        return f'{r(RD(1))} = {h(V(ops[0]))};', False
    if m == 'clr':
        d = RD(0)
        return f'{r(d)} = 0; c->z = 1;', False
    if m in ('movx', 'movy'):
        s, d = RD(0), RD(1)
        if m == 'movx':
            return f'{r(d)} = ({r(d)} & 0xFFFF0000u) | ({r(s)} & 0xFFFFu);', False
        return f'{r(d)} = ({r(d)} & 0xFFFFu) | ({r(s)} & 0xFFFF0000u);', False

    # ---- arithmetic
    if m in ('add', 'addc', 'sub', 'subb', 'cmp'):
        s, d = RD(0), RD(1)
        if m == 'add':
            return f'{r(d)} = gsp_add(c, {r(d)}, {r(s)}, 0);', False
        if m == 'addc':
            return f'{r(d)} = gsp_add(c, {r(d)}, {r(s)}, c->c);', False
        if m == 'sub':
            return f'{r(d)} = gsp_sub(c, {r(d)}, {r(s)}, 0);', False
        if m == 'subb':
            return f'{r(d)} = gsp_sub(c, {r(d)}, {r(s)}, c->c);', False
        return f'gsp_sub(c, {r(d)}, {r(s)}, 0);', False
    if m in ('addi', 'addk'):
        d = RD(1)
        return f'{r(d)} = gsp_add(c, {r(d)}, {h(V(ops[0]))}, 0);', False
    if m in ('subi', 'subk'):
        d = RD(1)
        return f'{r(d)} = gsp_sub(c, {r(d)}, {h(V(ops[0]))}, 0);', False
    if m == 'cmpi':
        return f'gsp_sub(c, {r(RD(1))}, {h(V(ops[0]))}, 0);', False
    if m == 'inc':
        d = RD(0)
        return f'{r(d)} = gsp_add(c, {r(d)}, 1, 0);', False
    if m == 'dec':
        d = RD(0)
        return f'{r(d)} = gsp_sub(c, {r(d)}, 1, 0);', False
    if m == 'neg':
        d = RD(0)
        return f'{r(d)} = gsp_sub(c, 0, {r(d)}, 0);', False
    if m == 'negb':
        d = RD(0)
        return f'{r(d)} = gsp_sub(c, 0, {r(d)}, c->c);', False
    if m == 'abs':
        d = RD(0)
        return (f'{{ uint32_t t = {r(d)}; c->n = (uint8_t)(t >> 31); {r(d)} = (t >> 31) ? 0u - t : t; '
                f'c->z = {r(d)} == 0; c->v = t == 0x80000000u; }}'), False
    if m in ('addxy', 'subxy'):
        s, d = RD(0), RD(1)
        return f'{r(d)} = gsp_{m}(c, {r(d)}, {r(s)});', False
    if m == 'cmpxy':
        return f'gsp_subxy(c, {r(RD(1))}, {r(RD(0))});', False
    if m == 'cvxyl':
        return f'{r(RD(1))} = gsp_cvxyl(c, {r(RD(0))});', False
    if m in ('mpys', 'mpyu', 'divs', 'divu', 'mods', 'modu'):
        return f'gsp_{m}(c, {RD(0)}, {RD(1)});', False

    # ---- logic
    if m in ('and', 'andn', 'or', 'xor'):
        s, d = RD(0), RD(1)
        op = {'and': f'&= {r(s)}', 'andn': f'&= ~{r(s)}', 'or': f'|= {r(s)}', 'xor': f'^= {r(s)}'}[m]
        return f'{r(d)} {op}; c->z = {r(d)} == 0;', False
    if m in ('andi', 'andni', 'ori', 'xori'):
        d = RD(1)
        v = V(ops[0]) & U32
        op = {'andi': f'&= {h(v)}', 'andni': f'&= {h(~v)}', 'ori': f'|= {h(v)}', 'xori': f'^= {h(v)}'}[m]
        return f'{r(d)} {op}; c->z = {r(d)} == 0;', False
    if m == 'not':
        d = RD(0)
        return f'{r(d)} = ~{r(d)}; c->z = {r(d)} == 0;', False
    if m == 'btst':
        d = RD(1)
        if xisa.is_reg(ops[0]):
            return f'c->z = !(({r(d)} >> ({r(RD(0))} & 31)) & 1);', False
        return f'c->z = !(({r(d)} >> {V(ops[0]) & 31}) & 1);', False
    if m in ('sext', 'zext'):
        d = RD(0)
        f = field(ops, 1)
        if m == 'sext':
            return f'{r(d)} = gsp_sext({r(d)}, c->fs[{f}]); GSP_NZ(c, {r(d)}); c->v = 0;', False
        return f'{r(d)} = gsp_zext({r(d)}, c->fs[{f}]); c->z = {r(d)} == 0;', False
    if m == 'lmo':
        s, d = RD(0), RD(1)
        return (f'{{ uint32_t t = {r(s)}; if (t) {{ int p = 31; while (!(t >> p)) p--; {r(d)} = 31u - (uint32_t)p; '
                f'c->z = 0; }} else {{ {r(d)} = 0; c->z = 1; }} }}'), False
    if m in ('sll', 'sla', 'srl', 'sra', 'rl'):
        d = RD(1)
        if xisa.is_reg(ops[0]):
            k = f'((0u - {r(RD(0))}) & 31)' if m in ('srl', 'sra') else f'({r(RD(0))} & 31)'
        else:
            k = str(V(ops[0]) & 31)
        return f'{r(d)} = gsp_{m}(c, {r(d)}, {k});', False

    # ---- stack, status
    if m in ('mmtm', 'mmfm'):
        p = RD(0)
        regs = sorted(R(t) for t in ops[1:])
        out = []
        if m == 'mmtm':
            for x in regs:
                out.append(f'{r(p)} -= 32; gsp_wr(c, {r(p)}, 32, {r(x)});')
        else:
            for x in reversed(regs):
                out.append(f'{r(x)} = gsp_rd(c, {r(p)}, 32); {r(p)} += 32;')
        return ' '.join(out), False
    if m == 'setf':
        fs = V(ops[0]) & 31
        fe = V(ops[1]) & 1
        f = field(ops, 2)
        return f'c->fs[{f}] = {fs or 32}; c->fe[{f}] = {fe};', False
    if m == 'exgf':
        d = RD(0)
        f = field(ops, 1)
        return (f'{{ uint32_t o = (uint32_t)(c->fs[{f}] & 31) | (uint32_t)c->fe[{f}] << 5; '
                f'c->fs[{f}] = (uint8_t)({r(d)} & 31); if (!c->fs[{f}]) c->fs[{f}] = 32; '
                f'c->fe[{f}] = (uint8_t)({r(d)} >> 5 & 1); {r(d)} = o; }}'), False
    if m == 'getpc':
        return f'{r(RD(0))} = {h(ctx.next_pc)};', False
    if m == 'getst':
        return f'{r(RD(0))} = gsp_get_st(c);', False
    if m == 'putst':
        return f'gsp_set_st(c, {r(RD(0))});', False
    if m == 'pushst':
        return 'gsp_push(c, gsp_get_st(c));', False
    if m == 'popst':
        return 'gsp_set_st(c, gsp_pop(c));', False
    if m == 'dint':
        return 'c->st_rest &= ~GSP_ST_IE;', False
    if m == 'eint':
        return 'c->st_rest |= GSP_ST_IE;', False
    if m == 'setc':
        return 'c->c = 1;', False
    if m == 'clrc':
        return 'c->c = 0;', False
    if m == 'nop':
        return ';', False

    # ---- control
    if m == 'rets':
        k = V(ops[0]) & 31 if n else 0
        extra = f' c->r[15] += {16 * k};' if k else ''
        return f'c->pc = gsp_pop(c);{extra} return;', True
    if m == 'reti':
        return 'gsp_set_st(c, gsp_pop(c)); c->pc = gsp_pop(c); return;', True
    if m == 'trap':
        return f'gsp_trap(c, {V(ops[0]) & 31}, {h(ctx.next_pc)}); return;', True
    if m == 'jump':
        return f'c->pc = {r(RD(0))}; return;', True
    if m == 'call':
        return f'gsp_push(c, {h(ctx.next_pc)}); c->pc = {r(RD(0))}; return;', True
    if m == 'exgpc':
        d = RD(0)
        return f'{{ uint32_t t = {r(d)}; {r(d)} = {h(ctx.next_pc)}; c->pc = t; return; }}', True
    if m in ('calla', 'callr'):
        t = ctx.target
        return f'gsp_push(c, {h(ctx.next_pc)}); {go(ctx, t)}', True
    if m.startswith('dsj'):
        d = RD(0)
        t = ctx.target
        test = {'dsj': f'--{r(d)} != 0', 'dsjs': f'--{r(d)} != 0', 'dsjeq': f'c->z && --{r(d)} != 0',
                'dsjne': f'!c->z && --{r(d)} != 0'}[m]
        return f'if ({test}) {go(ctx, t)}', False
    if (m.startswith('jr') or m.startswith('ja')) and m[2:] in xisa.CONDS:
        cond = COND[xisa.CONDS[m[2:]]]
        t = ctx.target
        if cond is None:
            return go(ctx, t), True
        return f'if ({cond}) {go(ctx, t)}', False

    # ---- graphics (rare: diagnostics, a few screens)
    if m == 'pixt':
        s, d = xisa.operand(ops[0]), xisa.operand(ops[1])
        if s[0] == 'ind' and d[0] == 'reg':
            return f'{r(R(ops[1]))} = gsp_rd(c, {r(R(xisa_reg_text(s[1])))}, 8);', False
        if s[0] == 'reg' and d[0] == 'indxy':
            return f'gsp_pixt_to_xy(c, {r(R(ops[0]))}, {r(R(xisa_reg_text(d[1])))});', False
        raise ValueError(f'pixt {ops}')
    if m == 'fill':
        return f'gsp_fill(c, {0 if ops[0].strip().upper() == "L" else 1});', False
    if m == 'pixblt':
        if [o.strip().upper() for o in ops] == ['B', 'XY']:
            return 'gsp_pixblt_b_xy(c);', False
        raise ValueError(f'pixblt {ops}')
    if m == 'line':
        return f'gsp_line(c, {V(ops[0]) & 1 if n else 0});', False
    if m == 'drav':
        return f'gsp_drav(c, {RD(0)}, {RD(1)});', False
    raise ValueError(f'no semantics for {m} {",".join(ops)}')


def move(byte, ops, ctx):
    s, d = xisa.operand(ops[0]), xisa.operand(ops[1])
    f = 0 if byte else field(ops, 2)
    ks, kd = s[0], d[0]
    if ks == 'reg' and kd == 'reg':
        return f'{{ uint32_t t = {r(R(ops[0]))}; {r(R(ops[1]))} = t; GSP_NZ(c, t); c->v = 0; }}'

    def load(o):
        """(pre, expr, post) of reading operand o."""
        k = o[0]
        if k == 'postinc':
            rn = R(xisa_reg_text(o[1]))
            if byte:
                return '', f'gsp_sext(gsp_rd(c, {r(rn)}, 8), 8)', f'{r(rn)} += 8;'
            return '', f'gsp_ld(c, {r(rn)}, {f})', f'{r(rn)} += c->fs[{f}];'
        if k == 'predec':
            rn = R(xisa_reg_text(o[1]))
            if byte:
                return f'{r(rn)} -= 8;', f'gsp_sext(gsp_rd(c, {r(rn)}, 8), 8)', ''
            return f'{r(rn)} -= c->fs[{f}];', f'gsp_ld(c, {r(rn)}, {f})', ''
        pre, a, post = addr_of(ctx, o)
        if byte:
            return pre, f'gsp_sext(gsp_rd(c, {a}, 8), 8)', post
        return pre, f'gsp_ld(c, {a}, {f})', post

    def store(o, val):
        k = o[0]
        if k == 'postinc':
            rn = R(xisa_reg_text(o[1]))
            if byte:
                return f'gsp_wr(c, {r(rn)}, 8, {val}); {r(rn)} += 8;'
            return f'gsp_st(c, {r(rn)}, {f}, {val}); {r(rn)} += c->fs[{f}];'
        if k == 'predec':
            rn = R(xisa_reg_text(o[1]))
            if byte:
                return f'{r(rn)} -= 8; gsp_wr(c, {r(rn)}, 8, {val});'
            return f'{r(rn)} -= c->fs[{f}]; gsp_st(c, {r(rn)}, {f}, {val});'
        pre, a, post = addr_of(ctx, o)
        if byte:
            return f'gsp_wr(c, {a}, 8, {val});'
        return f'gsp_st(c, {a}, {f}, {val});'

    if ks == 'reg':
        return f'{{ uint32_t t = {r(R(ops[0]))}; {store(d, "t")} }}'
    pre, expr, post = load(s)
    if kd == 'reg':
        return f'{{ {pre} uint32_t t = {expr}; {post} {r(R(ops[1]))} = t; GSP_NZ(c, t); c->v = 0; }}'
    return f'{{ {pre} uint32_t t = {expr}; {post} {store(d, "t")} }}'
