"""Source review of the indirect instructions without an adjacent indexed .long load.

Target lists describe the original linked game. A field name alone is not a closed set.
"""
from collections import defaultdict
from struct import unpack_from

from xlat import xgen


def reviewed_sites(asm, rom, tables):
    modules = {m.name: m for m in asm.modules}
    code = {m.pc_of(st) for m in asm.modules for st in m.stmts if st.kind == 'insn'}
    result = {}

    def add(sites, origin, name, values, condition):
        values = list(values)
        for target, operand in values:
            if target not in code:
                raise ValueError(f'{name}: {operand} at {target:08X} is not a linked instruction')
        for site in sites.split():
            if site in result:
                raise ValueError(f'duplicate review for {site}')
            result[site] = (origin, name, values, condition)

    def pointers(predicate):
        values = []
        for row in tables:
            if not predicate(row):
                continue
            offset = (int(row['site'], 16) - xgen.xasm.IMAGE_BASE) // 8
            value, = unpack_from('<I', rom, offset)
            if value != int(row['target'], 16):
                raise ValueError(f"{row['source']}: pointer differs in image")
            values.append((value, row['operand']))
        if not values:
            raise ValueError('no linked records for reviewed pointer family')
        return values

    def immediate(module, *names):
        return [(modules[module].eval_expr(n, 0) & 0xffffffff, n) for n in names]

    # Collect every named writer of these RAM fields across the linked modules.
    # A new writer with a different value flow must be reviewed before publishing the map.
    stores = defaultdict(list)
    script_calls = defaultdict(list)
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind == 'insn' and st.arg[0] == 'move':
                args = [s.lower() for s in st.arg[1]]
                if len(args) == 3 and args[1] in ('@which_screen', '@mess_justify', '*a13(sp_hitgnd_code)'):
                    prev = mod.stmts[st.idx - 1]
                    if (args[2] != 'l' or prev.kind != 'insn' or prev.arg[0] != 'movi'
                            or prev.arg[1][1].lower() != args[0]):
                        raise ValueError(f'{st.loc}: inspect field writer')
                    operand = prev.arg[1][0]
                    stores[args[1]].append((mod.eval_expr(operand, prev.idx) & 0xffffffff, operand))
            if st.kind != 'data' or st.arg[0] != '.word':
                continue
            fields = tuple(v.upper() for v in st.arg[1])
            if fields not in (('ASP_CODE',), ('CANI_CODE',), ('ASP_SETLONG', 'SP_HITGND_CODE')):
                continue
            ptr = mod.stmts[st.idx + 1]
            if ptr.kind != 'data' or ptr.arg[0] != '.long' or len(ptr.arg[1]) != 1:
                raise ValueError(f'{st.loc}: missing script callback operand')
            offset = (mod.pc_of(ptr) - xgen.xasm.IMAGE_BASE) // 8
            value, = unpack_from('<I', rom, offset)
            script_calls[fields].append((value, ptr.arg[1][0]))

    add('FF801800', 'field_writers', 'WHICH_SCREEN', stores['@which_screen'],
        'DISPLAY.ASM:862 reads the active screen callback selected by display, transitions or DCS.')
    add('FF806350', 'immediate', 'dcode_p', immediate('display', 'scrn_scale'),
        'DISPLAY.ASM:2461-2463 writes and jumps using the same A0.')
    add('FF808AA0', 'record_field', 'ALARM_TAB',
        pointers(lambda r: '>alarm_mac:5' in r['source'].lower()),
        'MAIN.ASM:150-178 scans the nonzero dated records; the callback is at bit offset 64.')
    add('FF809EA0', 'record_field', 'AddressTable',
        pointers(lambda r: r['module'] == 'main' and r['owner_label'] == 'AddressTable'),
        'MAIN.ASM:326-336 rejects signed indices outside 0..4 before disabling interrupts.')
    add('FF863E50', 'script_operand', 'ASP_CODE', script_calls[('ASP_CODE',)],
        'SPECIAL.ASM:2409-2414 consumes the long immediately following the ASP_CODE opcode.')
    add('FF86D610', 'field_writers', 'SP_HITGND_CODE',
        stores['*a13(sp_hitgnd_code)'] + script_calls['ASP_SETLONG', 'SP_HITGND_CODE'],
        'SPECIAL.ASM:3715-3737 default bounce; the bat script replaces it with ASP_SETLONG at 2605.')
    # GETUP declares only 48 two-long rows even though REACT1 has 56 attack IDs.
    # The next five callback positions happen to read zero. The last three read
    # non-code; their reaction paths are exercised by check_wrestler_hit.
    recovery = modules['getup']
    hit_table, = [label for label in recovery.labels if label.endswith('#hit_table')]
    base = (recovery.label_value(hit_table) - xgen.xasm.IMAGE_BASE) // 8
    if recovery.label_value('_null') != recovery.label_value(hit_table) + 48 * 64:
        raise ValueError('GETUP: recovery table boundary changed')
    extra = [unpack_from('<I', rom, base + i * 8 + 4)[0] for i in range(48, 56)]
    if any(extra[:5]) or any(not v or v in code for v in extra[5:]):
        raise ValueError('GETUP: recheck attack modes beyond the declared table')
    add('FF87E210', 'record_field', 'GETUP hit_table +32',
        pointers(lambda r: r['module'] == 'getup' and r['owner_label'].endswith('#hit_table')),
        'GETUP.ASM:35-51 requires no active timer, DELAY_METER=0 and nonzero callback; see GETUP bounds review.')
    add('FF8AD360', 'conditional_immediate', 'sound channel',
        immediate('dcssound', 'tsnd1', 'tsnd2', 'tsnd3', 'tsnd4'),
        'DCSSOUND.ASM:2129-2176 all four occupied; A6 selects the lowest priority eligible for preemption.')
    add('FF8F0F20 FF8F1690', 'field_writers', 'mess_justify', stores['@mess_justify'],
        'STRING.ASM:523,601 newline dispatch uses the justification set by the active print routine.')
    add('FF8F1F70', 'descriptor_methods', 'JAM_STR',
        pointers(lambda r: '>jam_str:7' in r['source'].lower()),
        'STRING.ASM:693-708 consumes the inline print method after the message header.')
    add('FF90BED0 FF90BF70', 'descriptor_methods', 'MESS_MAC',
        pointers(lambda r: '>mess_mac:5' in r['source'].lower()),
        'AUDIT.ASM:2655-2689 uses the aligned message header or the A1 restored by LM_SETUP.')
    add('FF95A3A0', 'caller_argument', 'winstreak formatter', immediate('hstd', 'copy_string'),
        'HSTD.ASM:772-776 sole caller supplies A5; 1329-1345 saves and restores it across BEGINOBJW.')
    add('FF95E4A0', 'field_writers', 'which_entry',
        immediate('hstd', 'enter_initials_beaten', 'enter_initials_top_20', 'enter_initials_streak'),
        'HSTD.ASM:1841,1860,1884,1897 pass A10 to the score process constructed at 1901.')
    add('FF964030', 'field_writers', 'which_level',
        immediate('hstd', 'FIND_HIGH_TABLE_LEVEL', 'FIND_LOW_TABLE_LEVEL'),
        'HSTD.ASM:1833,1857,1882,1895 select low or high ranking before storing A11 at 1908.')
    for sites, prompts in [('FF95EC70 FF95F370 FF95FB10', ('a_mess', 'b_mess')),
                           ('FF95EE30', ('7_mes', '8_mes')),
                           ('FF95FC30', tuple(f'{i}_mes' for i in range(1, 7)))]:
        suffixes = tuple('#enterinit' + p for p in prompts)
        values = pointers(lambda r: r['module'] == 'hstd' and '>jam_str:7' in r['source'].lower()
                          and r['owner_label'].endswith(suffixes))
        if len(values) != len(prompts):
            raise ValueError(f'{sites}: missing initials prompt')
        add(sites, 'record_field', 'initials JAM_STR', values,
            'HSTD.ASM:2048-2226 selects a side-specific prompt; the shared #go restores the second descriptor.')

    def exchange_returns(module, locations):
        mod = modules[module]
        entries = [(mod.pc_of(s) + s.size, 'after ' + str(s.loc)) for s in mod.stmts
                   if str(s.loc) in locations and s.kind == 'insn' and s.arg[0] == 'exgpc']
        if len(entries) != len(locations):
            raise ValueError(f'{module}: expected EXGPC return locations {locations}')
        return entries

    add('FF88B940', 'exchange_return', 'drn_combo', exchange_returns('drone', {'DRONE.ASM:924'}),
        'DRONE.ASM:924 exchanges script PC with A9; drn_combo saves that continuation in A1 before changing A9.')
    add('FF97CBD0 FF97CC40 FF97CD70', 'exchange_return', 'rope_update',
        exchange_returns('ropes', {'ROPES.ASM:406'}),
        'ROPES.ASM:389-406 sole rope_update caller; A10 holds the instruction following EXGPC.')
    add('FF97CFE0', 'exchange_return', 'fastanic', exchange_returns('ropes', {'ROPES.ASM:516', 'ROPES.ASM:521'}),
        'ROPES.ASM:399,514-523 the two fastanic calls return to the next instruction using A14.')
    add('FF9DBCD0', 'table_or_immediate', 'REACT1 hit_table + turnbuckle',
        pointers(lambda r: r['module'] == 'react1' and r['owner_label'].endswith('#hit_table'))
        + immediate('react1', 'hit_ontbukl'),
        'REACT1.ASM:562-589 turnbuckle override except four attack modes; otherwise use the ATTACK_MODE row.')
    add('FFCD40E0', 'script_operand', 'CANI_CODE', script_calls[('CANI_CODE',)],
        'CROWD.ASM:166-170 consumes the next long; PROGRESS.ASM supplies urn and water script callbacks.')

    # These are specific operator routes. AUDIT also contains live game code.
    for site, field, why in [
        ('FF8FE740', 'AD_ROUT', 'ADJUST.ASM:121-139 selected operator adjustment in GO_ADJ'),
        ('FF902C60', 'AD_NAMEIT', 'ADJUST.ASM:1241-1243 value formatter in the adjustment menu'),
        ('FF910720', 'B_MENU', 'TEST.ASM:496-519 selected diagnostic menu action'),
        ('FF911090', 'LM_SETUP', 'TEST.ASM:706-710 operator menu text with selected PDATA'),
        ('FF915380', 'MR_TCAL', 'TEST.ASM:1614-1625 diagnostic menu title formatter'),
        ('FF918360', 'PDATA', 'TEST.ASM:2752-2761 operator confirmation before the requested action'),
        ('FF942880', 'AD_ROUT', 'MENU.ASM:2353-2365 operator clock adjustment'),
        ('FF944EC0', 'AD_NAMEIT', 'MENU.ASM:2639-2642 clock value formatter'),
        ('FF950BB0', 'AUD_ROUTINE', 'MENU.ASM:4102-4111 operator audit report formatter'),
    ]:
        add(site, 'cabinet_only', field, [], why)
    return result
