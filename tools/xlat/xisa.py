"""TMS34010 instructions: operand parsing and encoding, written for our translator (from the TMS34010 instruction set).

encode(mnem, ops, ctx) -> list of 16-bit words. ctx gives:
    ctx.value(expr_text) -> int, or raises xexpr.Undefined when the value is not known yet
    ctx.pc               -> the instruction's bit address
    ctx.final            -> True on the last pass (unknown values are errors then)
Sizes depend on values only for MOVI/ADDI/SUBI/CMPI (16-bit form when the value is known and fits) and relative
jumps (short form when the target is near); the layout passes iterate until addresses settle.
"""
import re

import xexpr


class IsaError(Exception):
    pass


B_ALIASES = {'saddr': 0, 'sptch': 1, 'daddr': 2, 'dptch': 3, 'offset': 4, 'wstart': 5, 'wend': 6, 'dydx': 7,
             'color0': 8, 'color1': 9, 'count': 10, 'inc1': 11, 'inc2': 12, 'pattrn': 13, 'temp': 14}


def reg(text):
    """'a5' -> ('a', 5); 'sp' -> ('sp', 15); B-file aliases; None if not a register."""
    t = text.strip().lower()
    if t == 'sp':
        return ('sp', 15)
    m = re.fullmatch(r'([ab])(\d{1,2})', t)
    if m and int(m.group(2)) <= 15:
        n = int(m.group(2))
        return (m.group(1), n) if n < 15 else ('sp', 15)
    if t in B_ALIASES:
        return ('b', B_ALIASES[t])
    return None


def is_reg(text):
    return reg(text) is not None


def split_ops(text):
    """Operands split on commas outside quotes and brackets."""
    out, cur, depth, q = [], '', 0, None
    for ch in text:
        if q:
            cur += ch
            if ch == q:
                q = None
            continue
        if ch in '"\'':
            q = ch
        elif ch in '([':
            depth += 1
        elif ch in ')]':
            depth -= 1
        elif ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
            continue
        cur += ch
    if cur.strip() or out:
        out.append(cur.strip())
    return out


def operand(text):
    t = text.strip()
    r = reg(t)
    if r:
        return ('reg', r)
    m = re.fullmatch(r'\*\s*(\w+)\s*\+', t)
    if m and reg(m.group(1)):
        return ('postinc', reg(m.group(1)))
    m = re.fullmatch(r'-\s*\*\s*(\w+)', t) or re.fullmatch(r'\*\s*-\s*(\w+)', t)
    if m and reg(m.group(1)):
        return ('predec', reg(m.group(1)))
    m = re.fullmatch(r'\*\s*(\w+)\s*\.\s*xy', t, re.I)
    if m and reg(m.group(1)):
        return ('indxy', reg(m.group(1)))
    m = re.fullmatch(r'\*\s*(\w+)\s*\((.*)\)', t, re.S)
    if m and reg(m.group(1)):
        return ('disp', reg(m.group(1)), m.group(2))
    m = re.fullmatch(r'\*\s*(\w+)', t)
    if m and reg(m.group(1)):
        return ('ind', reg(m.group(1)))
    if t.startswith('@'):
        return ('abs', t[1:])
    return ('imm', t)


CONDS = {'uc': 0, '': 0, 'p': 1, 'ls': 2, 'hi': 3, 'lt': 4, 'ge': 5, 'le': 6, 'gt': 7, 'c': 8, 'b': 8, 'lo': 8,
         'nc': 9, 'nb': 9, 'hs': 9, 'eq': 10, 'z': 10, 'ne': 11, 'nz': 11, 'v': 12, 'nv': 13, 'n': 14, 'nn': 15,
         # XY compares: N = X zero, V = X sign, Z = Y zero, C = Y sign
         'yz': 10, 'ynz': 11, 'yn': 8, 'ynn': 9, 'xz': 14, 'xnz': 15, 'xn': 12, 'xnn': 13,
         'yle': 2, 'ygt': 3, 'xle': 4, 'xgt': 5}


def w16(v):
    return v & 0xFFFF


def lw(v):
    v &= 0xFFFFFFFF
    return [v & 0xFFFF, v >> 16]


def sfits16(v):
    return -0x8000 <= v <= 0x7FFF


class Ctx:
    def __init__(self, value, pc, final, force_long=False):
        self.value, self.pc, self.final, self.force_long = value, pc, final, force_long
        self.reloc = None  # reloc(expr) -> True when the value depends on an address (a label)

    def val(self, text, default=0):
        try:
            return self.value(text)
        except xexpr.Undefined:
            if self.final:
                raise
            return None


def rr(r):
    """(file bit, number) of a register; SP takes the file of the other operand (resolved by the caller)."""
    return r


def same_file(rs, rd, what):
    """R bit for two registers that must be in one file (SP goes with either)."""
    fs, fd = rs[0], rd[0]
    if fs == 'sp' and fd == 'sp':
        return 0
    if fs == 'sp':
        return 1 if fd == 'b' else 0
    if fd == 'sp':
        return 1 if fs == 'b' else 0
    if fs != fd:
        raise IsaError(f'{what}: registers in different files')
    return 1 if fs == 'b' else 0


def rbit(r):
    return 1 if r[0] == 'b' else 0


def two_reg(base, rs, rd, what):
    return base | (rs[1] << 5) | (same_file(rs, rd, what) << 4) | rd[1]


def one_reg(base, r):
    return base | (rbit(r) << 4) | r[1]


def field_bit(ops, i):
    """The F bit from an optional field operand at index i (W/0 -> 0, L/1 -> 1)."""
    if len(ops) <= i:
        return 0
    f = ops[i].strip().upper()
    if f in ('W', '0'):
        return 0
    if f in ('L', '1'):
        return 1
    raise IsaError(f'bad field {ops[i]!r}')


def strip_hint(text):
    t = text.strip()
    if re.search(r'\.[SsLl]$', t) and not reg(t[:-2]):
        return t[:-2], t[-1].lower()
    return t, None


REG_REG = {
    'add': 0x4000, 'addc': 0x4200, 'and': 0x5000, 'andn': 0x5200, 'btst': 0x4A00, 'cmp': 0x4800, 'divs': 0x5800,
    'divu': 0x5A00, 'lmo': 0x6A00, 'mods': 0x6C00, 'modu': 0x6E00, 'mpys': 0x5C00, 'mpyu': 0x5E00, 'or': 0x5400,
    'sub': 0x4400, 'subb': 0x4600, 'xor': 0x5600, 'addxy': 0xE000, 'subxy': 0xE200, 'cmpxy': 0xE400,
    'cpw': 0xE600, 'cvxyl': 0xE800, 'movx': 0xEC00, 'movy': 0xEE00, 'drav': 0xF600,
    'rl': 0x6800, 'sla': 0x6000, 'sll': 0x6200, 'sra': 0x6400, 'srl': 0x6600,
}
SHIFT_K = {'rl': 0x3000, 'sla': 0x2000, 'sll': 0x2400, 'sra': 0x2800, 'srl': 0x2C00}
ONE_REG = {'abs': 0x0380, 'neg': 0x03A0, 'negb': 0x03C0, 'not': 0x03E0, 'getpc': 0x0140, 'getst': 0x0180,
           'putst': 0x01A0, 'exgpc': 0x0120, 'jump': 0x0160, 'call': 0x0920, 'rev': 0x0020}
NO_OPS = {'clrc': 0x0320, 'setc': 0x0DE0, 'dint': 0x0360, 'eint': 0x0D60, 'emu': 0x0100, 'nop': 0x0300,
          'popst': 0x01C0, 'pushst': 0x01E0, 'reti': 0x0940}


def encode(mnem, ops, ctx):
    m = mnem.lower()
    n = len(ops)

    def R(i):
        o = operand(ops[i])
        if o[0] != 'reg':
            raise IsaError(f'{m}: operand {i + 1} {ops[i]!r} is not a register')
        return o[1]

    if m in NO_OPS:
        return [NO_OPS[m]]
    if m in ONE_REG and n == 1:
        return [one_reg(ONE_REG[m], R(0))]
    if m == 'rets':
        v = ctx.val(ops[0]) if n else 0
        return [0x0960 | ((v or 0) & 31)]
    if m == 'trap':
        return [0x0900 | ((ctx.val(ops[0]) or 0) & 31)]
    if m in ('clr',):
        r = R(0)
        return [two_reg(0x5600, r, r, m)]
    if m in ('inc', 'dec'):
        return [one_reg(0x1020 if m == 'inc' else 0x1420, R(0))]
    if m in ('addk', 'subk', 'movk'):
        k = ctx.val(ops[0])
        base = {'addk': 0x1000, 'subk': 0x1400, 'movk': 0x1800}[m]
        k = 1 if k is None else k
        if not 1 <= k <= 32 and ctx.final:
            raise IsaError(f'{m}: constant {k} out of range')
        return [one_reg(base | ((k & 31) << 5), R(1))]
    if m in SHIFT_K or m == 'btst':
        if n == 2 and operand(ops[0])[0] == 'reg':
            return [two_reg(REG_REG[m], R(0), R(1), m)]
        k = ctx.val(ops[0]) or 0
        if m == 'btst':
            return [one_reg(0x1C00 | (((~k) & 31) << 5), R(1))]
        if m in ('sra', 'srl'):
            k = (-k) & 31
        return [one_reg(SHIFT_K[m] | ((k & 31) << 5), R(1))]
    if m in REG_REG and n == 2:
        return [two_reg(REG_REG[m], R(0), R(1), m)]
    if m == 'swap':
        raise IsaError('swap is a macro')
    if m in ('movi', 'addi', 'subi', 'cmpi', 'andi', 'andni', 'ori', 'xori'):
        rd = R(1)
        forced = ops[2].strip().upper() if n > 2 else None
        v = ctx.val(ops[0])
        if m in ('andi', 'andni', 'ori', 'xori'):
            long_ = True
        elif forced == 'L':
            long_ = True
        elif forced == 'W':
            long_ = False
        else:
            long_ = v is None or not sfits16(v) or (ctx.reloc is not None and ctx.reloc(ops[0]))
        v = v or 0
        if m == 'movi':
            return [one_reg(0x09E0 if long_ else 0x09C0, rd)] + (lw(v) if long_ else [w16(v)])
        if m == 'addi':
            return [one_reg(0x0B20 if long_ else 0x0B00, rd)] + (lw(v) if long_ else [w16(v)])
        if m == 'subi':
            return [one_reg(0x0D00 if long_ else 0x0BE0, rd)] + (lw(~v) if long_ else [w16(~v)])
        if m == 'cmpi':
            return [one_reg(0x0B60 if long_ else 0x0B40, rd)] + (lw(~v) if long_ else [w16(~v)])
        if m == 'andi':
            return [one_reg(0x0B80, rd)] + lw(~v)
        if m == 'andni':
            return [one_reg(0x0B80, rd)] + lw(v)
        if m == 'ori':
            return [one_reg(0x0BA0, rd)] + lw(v)
        if m == 'xori':
            return [one_reg(0x0BC0, rd)] + lw(v)
    if m in ('calla',):
        v = ctx.val(ops[0]) or 0
        return [0x0D5F] + lw(v)
    if m == 'callr':
        t = ctx.val(strip_hint(ops[0])[0])
        d = 0 if t is None else (t - (ctx.pc + 32)) // 16
        if t is not None and not sfits16(d) and ctx.final:
            raise IsaError('callr out of range')
        return [0x0D3F, w16(d)]
    if m == 'dsj' and not ctx.force_long:
        # GSPA takes the one-word DSJS when the target is near, either way (the L1.30 ROM: check_real_rom.py)
        t = ctx.val(strip_hint(ops[1])[0])
        d = None if t is None else (t - (ctx.pc + 16)) // 16
        if d is None or -31 <= d <= 31:
            back = d is not None and d < 0
            return [one_reg(0x3800 | (0x400 if back else 0) | ((abs(d or 0) & 31) << 5), R(0))]
    if m in ('dsj', 'dsjeq', 'dsjne'):
        r = R(0)
        t = ctx.val(strip_hint(ops[1])[0])
        d = 0 if t is None else (t - (ctx.pc + 32)) // 16
        if t is not None and not sfits16(d) and ctx.final:
            raise IsaError(f'{m} out of range')
        return [one_reg({'dsj': 0x0D80, 'dsjeq': 0x0DA0, 'dsjne': 0x0DC0}[m], r), w16(d)]
    if m == 'dsjs':
        r = R(0)
        t = ctx.val(strip_hint(ops[1])[0])
        d = 0 if t is None else (t - (ctx.pc + 16)) // 16
        back = d < 0
        if abs(d) > 31 and ctx.final:
            raise IsaError(f'dsjs out of range ({d})')
        return [one_reg(0x3800 | (0x400 if back else 0) | ((abs(d) & 31) << 5), r)]
    if m.startswith('ja') and m[2:] in CONDS:
        cc = CONDS[m[2:]]
        v = ctx.val(strip_hint(ops[0])[0]) or 0
        return [0xC080 | (cc << 8)] + lw(v)
    if m.startswith('jr') and m[2:] in CONDS:
        return jr(CONDS[m[2:]], ops, ctx)
    if m in ('mmtm', 'mmfm'):
        p = R(0)
        mask = 0
        for t in ops[1:]:
            r = reg(t)
            if r is None:
                raise IsaError(f'{m}: {t!r}')
            if (r[0] == 'b') != (p[0] == 'b') and r[0] != 'sp' and p[0] != 'sp':
                raise IsaError(f'{m}: mixed files')
            bit = r[1]
            mask |= (0x8000 >> bit) if m == 'mmtm' else (1 << bit)
        return [one_reg(0x0980 if m == 'mmtm' else 0x09A0, p), mask]
    if m == 'setf':
        fs = ctx.val(ops[0]) or 0
        fe = ctx.val(ops[1]) or 0
        f = field_bit(ops, 2)
        return [0x0540 | (f << 9) | ((fe & 1) << 5) | (fs & 31)]
    if m in ('sext', 'zext'):
        f = field_bit(ops, 1)
        return [one_reg((0x0500 if m == 'sext' else 0x0520) | (f << 9), R(0))]
    if m == 'exgf':
        f = field_bit(ops, 1)
        return [one_reg(0xD500 | (f << 9), R(0))]
    if m == 'fill':
        t = ops[0].strip().upper()
        return [0x0FC0 if t == 'L' else 0x0FE0]
    if m == 'pixblt':
        a, b = ops[0].strip().upper(), ops[1].strip().upper()
        return [{('B', 'L'): 0x0F80, ('B', 'XY'): 0x0FA0, ('L', 'L'): 0x0F00, ('L', 'XY'): 0x0F20,
                 ('XY', 'L'): 0x0F40, ('XY', 'XY'): 0x0F60}[(a, b)]]
    if m == 'line':
        z = ctx.val(ops[0]) if n else 0
        return [0xDF9A if z else 0xDF1A]
    if m == 'pixt':
        s, d = operand(ops[0]), operand(ops[1])
        if s[0] == 'reg' and d[0] == 'ind':
            return [two_reg(0xF800, s[1], d[1], m)]
        if s[0] == 'reg' and d[0] == 'indxy':
            return [two_reg(0xF000, s[1], d[1], m)]
        if s[0] == 'ind' and d[0] == 'reg':
            return [two_reg(0xFA00, s[1], d[1], m)]
        if s[0] == 'indxy' and d[0] == 'reg':
            return [two_reg(0xF200, s[1], d[1], m)]
        if s[0] == 'ind' and d[0] == 'ind':
            return [two_reg(0xFC00, s[1], d[1], m)]
        if s[0] == 'indxy' and d[0] == 'indxy':
            return [two_reg(0xF400, s[1], d[1], m)]
        raise IsaError(f'pixt {ops}')
    if m == 'move':
        return move(ops, ctx, byte=False)
    if m == 'movb':
        return move(ops, ctx, byte=True)
    raise IsaError(f'unknown instruction {mnem} {",".join(ops)}')


def jr(cc, ops, ctx):
    """Short form (8-bit word offset, not 0 or -128) when the target is near, else 16-bit. A jump once made long stays
    long (ctx.force_long), so the layout passes converge."""
    target, hint = strip_hint(ops[0])
    t = ctx.val(target)
    if not ctx.force_long:
        if t is None:
            return [0xC000 | (cc << 8) | 1]
        d = (t - (ctx.pc + 16)) // 16
        # 0 and -128 (0x80) mark the long and the absolute forms: a jump there is long (BAM.ASM jruc
        # attack_bellyflop at -128)
        if -127 <= d <= 127 and d != 0:
            return [0xC000 | (cc << 8) | (d & 0xFF)]
        if d == 0:  # to the next instruction: GSPA puts a NOP there (PAL.ASM fade_up's last jruc)
            return [0x0300]
    d = 0 if t is None else (t - (ctx.pc + 32)) // 16
    if not sfits16(d) and ctx.final:
        raise IsaError('jr out of range')
    return [0xC000 | (cc << 8), w16(d)]


def disp16(ctx, text):
    v = ctx.val(text)
    return w16(v or 0)


def move(ops, ctx, byte):
    n = len(ops)
    s, d = operand(ops[0]), operand(ops[1])
    f = 0 if byte else field_bit(ops, 2)
    ks, kd = s[0], d[0]
    if byte:
        if ks == 'reg' and kd == 'ind':
            return [two_reg(0x8C00, s[1], d[1], 'movb')]
        if ks == 'ind' and kd == 'reg':
            return [two_reg(0x8E00, s[1], d[1], 'movb')]
        if ks == 'ind' and kd == 'ind':
            return [two_reg(0x9C00, s[1], d[1], 'movb')]
        if ks == 'reg' and kd == 'disp':
            return [two_reg(0xAC00, s[1], d[1], 'movb'), disp16(ctx, d[2])]
        if ks == 'disp' and kd == 'reg':
            return [two_reg(0xAE00, s[1], d[1], 'movb'), disp16(ctx, s[2])]
        if ks == 'disp' and kd == 'disp':
            return [two_reg(0xBC00, s[1], d[1], 'movb'), disp16(ctx, s[2]), disp16(ctx, d[2])]
        if ks == 'reg' and kd == 'abs':
            return [one_reg(0x05E0, s[1])] + lw(ctx.val(d[1]) or 0)
        if ks == 'abs' and kd == 'reg':
            return [one_reg(0x07E0, d[1])] + lw(ctx.val(s[1]) or 0)
        if ks == 'abs' and kd == 'abs':
            return [0x0340] + lw(ctx.val(s[1]) or 0) + lw(ctx.val(d[1]) or 0)
        raise IsaError(f'movb {ops}')
    F = f << 9
    if ks == 'reg' and kd == 'reg':
        if (s[1][0] == 'b') == (d[1][0] == 'b') or 'sp' in (s[1][0], d[1][0]):
            return [two_reg(0x4C00, s[1], d[1], 'move')]
        # across files: R is the source's file
        return [0x4E00 | (s[1][1] << 5) | (rbit(s[1]) << 4) | d[1][1]]
    if ks == 'reg':
        tab = {'ind': 0x8000, 'predec': 0xA000, 'postinc': 0x9000}
        if kd in tab:
            return [two_reg(tab[kd] | F, s[1], d[1], 'move')]
        if kd == 'disp':
            return [two_reg(0xB000 | F, s[1], d[1], 'move'), disp16(ctx, d[2])]
        if kd == 'abs':
            return [one_reg(0x0580 | F, s[1])] + lw(ctx.val(d[1]) or 0)
    if kd == 'reg':
        tab = {'ind': 0x8400, 'predec': 0xA400, 'postinc': 0x9400}
        if ks in tab:
            return [two_reg(tab[ks] | F, s[1], d[1], 'move')]
        if ks == 'disp':
            return [two_reg(0xB400 | F, s[1], d[1], 'move'), disp16(ctx, s[2])]
        if ks == 'abs':
            return [one_reg(0x05A0 | F, d[1])] + lw(ctx.val(s[1]) or 0)
    pairs = {('ind', 'ind'): 0x8800, ('predec', 'predec'): 0xA800, ('postinc', 'postinc'): 0x9800}
    if (ks, kd) in pairs:
        return [two_reg(pairs[(ks, kd)] | F, s[1], d[1], 'move')]
    if ks == 'disp' and kd == 'postinc':
        return [two_reg(0xD000 | F, s[1], d[1], 'move'), disp16(ctx, s[2])]
    if ks == 'disp' and kd == 'disp':
        return [two_reg(0xB800 | F, s[1], d[1], 'move'), disp16(ctx, s[2]), disp16(ctx, d[2])]
    if ks == 'abs' and kd == 'postinc':
        return [one_reg(0xD400 | F, d[1])] + lw(ctx.val(s[1]) or 0)
    if ks == 'abs' and kd == 'abs':
        return [0x05C0 | F] + lw(ctx.val(s[1]) or 0) + lw(ctx.val(d[1]) or 0)
    raise IsaError(f'move {ops}')
