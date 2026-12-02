"""Inventory producers of MPROC's saved A7. Keep non-immediate arguments visible."""
from struct import unpack_from

from xlat import xgen


def process_wakes(asm, rom, tables):
    switch_entries = []
    procedures = {}
    for mod in asm.modules:
        if mod.name == 'wrestle':
            start = (mod.label_value('switch_t') - xgen.xasm.IMAGE_BASE) // 8
            for index in range(32):  # switch_unstack masks to five bits
                pid, target = unpack_from('<HI', rom, start + index * 6)
                if pid:
                    switch_entries.append((target, f'switch_t[{index}]'))
        for st in mod.stmts:
            if st.kind != 'data' or st.arg[0] != '.word':
                continue
            if 'seq' not in mod.name and not any(v.upper() in ('ANI_SNOT', 'ANI_CREATEPROC') for v in st.arg[1]):
                continue
            for delta, _, value in xgen.xasm.data_bytes(mod, st):
                if value not in (0x8057, 0x8065):
                    continue
                # Decode the actual word; a numeric alias must not silently escape the review.
                at = mod.pc_of(st) + delta + 16
                nxt = mod.stmts[st.idx + 1]
                if mod.pc_of(nxt) != at or nxt.kind != 'data' or nxt.arg[0] != '.long':
                    raise ValueError(f'{st.loc}: inspect possible process opcode in sequence data')
                target, = unpack_from('<I', rom, (at - xgen.xasm.IMAGE_BASE) // 8)
                procedures.setdefault(value, []).append((target, nxt.arg[1][0]))

    def named(mod, labels):
        return [(mod.eval_expr(label, 0) & 0xffffffff, label) for label in labels]

    # Calls where A7 comes from a table, a join, or a caller of the P_FORK wrapper.
    def indirect(mod, loc):
        if loc == 'WRESTLE.ASM:572':
            return 'switch_table', switch_entries
        if loc == 'WRESTLE2.ASM:4075':
            return 'special_move_list', [(int(r['target'], 16), r['operand']) for r in tables
                                          if r['kind'] == 'special_move' and int(r['target'], 16)]
        if loc in ('ANIM.ASM:3208', 'ANIM.ASM:3746'):
            opcode = 0x8057 if loc == 'ANIM.ASM:3208' else 0x8065
            return 'animation_operand', procedures.get(opcode, [])
        if loc == 'TEST.ASM:1098':
            return 'menu_join', named(mod, ('BD_SLAVE', 'GM_SLAVE'))
        if loc == 'HSTD.ASM:1904':
            return 'score_entry', named(mod, ('SPECIAL_ENTRY', 'do_entry_time', 'do_entry'))
        if loc == 'PROGRESS.ASM:3981':
            return 'water_script', named(mod, ('MOVE_WATER',))
        return 'inspect_A7', []


    code = {m.pc_of(s) for m in asm.modules for s in m.stmts if s.kind == 'insn'}
    rows, fork_callers = [], []
    fork = None
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind != 'insn':
                continue
            op, args = st.arg
            if op not in ('calla', 'callr', 'jauc') or not args:
                continue
            name = args[0].upper()
            if name not in ('GETPRC', 'GETPRC_INSERT', 'GETSPRC', 'PRCLSP', 'PRCSLP', 'XFERPROC', 'P_FORK'):
                continue
            target = None
            if name == 'PRCSLP' and op in ('calla', 'callr'):
                target = mod.pc_of(st) + st.size
                basis = 'sleep_return'
                operand = 'after ' + str(st.loc)
            else:
                basis, operand = 'inspect_A7', ''
                # Stay within the current basic block. Only skip assignments that
                # provably leave A7 untouched, including auto-increment addressing.
                for i in range(st.idx - 1, -1, -1):
                    prev = mod.stmts[i]
                    if prev.kind != 'insn':
                        break
                    ins, fields = prev.arg
                    if ins == 'movi' and fields[1].lower() == 'a7':
                        operand = fields[0]
                        target = mod.eval_expr(operand, prev.idx) & 0xffffffff
                        basis = 'immediate'
                        break
                    if ins not in ('move', 'movk', 'movi', 'clr') or any('a7' in f.lower() for f in fields):
                        break
            if str(st.loc) == 'HSTD.ASM:175' and name == 'GETPRC':
                fork = (str(st.loc), f'{mod.pc_of(st):08X}', name)
                continue
            if target is None:
                basis, values = indirect(mod, str(st.loc))
                if not values:
                    basis = 'no_linked_opcode' if basis == 'animation_operand' else basis
                    rows.append((str(st.loc), f'{mod.pc_of(st):08X}', name, basis, '', ''))
                for address, label in values:
                    if address not in code:
                        raise ValueError(f'{st.loc}: invalid process target {label}')
                    rows.append((str(st.loc), f'{mod.pc_of(st):08X}', name, basis, f'{address:08X}', label))
                continue
            if name == 'P_FORK':
                fork_callers.append((target, operand))
            if target not in code:
                raise ValueError(f'{st.loc}: {operand} is not a linked instruction')
            rows.append((str(st.loc), f'{mod.pc_of(st):08X}', name, basis,
                         '' if target is None else f'{target:08X}', operand))
    if not fork or not fork_callers:
        raise ValueError('missing linked P_FORK callers')
    for address, label in fork_callers:
        rows.append((*fork, 'fork_argument', f'{address:08X}', label))
    return rows
