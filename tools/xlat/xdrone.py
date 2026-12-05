"""Recover complete drone command streams from the assembled selection and script tables."""
import struct

import xasm


def reader(rom, kind):
    def read(address, width):
        offset = (address - xasm.IMAGE_BASE) // 8
        if address % 8 or offset < 0 or kind[offset:offset + width] != bytes([2]) * width:
            raise ValueError(f'drone data expects {width} bytes at {address:08X}')
        return int.from_bytes(rom[offset:offset + width], 'little')
    return read


def signed(word, width):
    high = 1 << (width - 1)
    return (word ^ high) - high


def selection_tables(mod, read):
    distances, matches, layouts = [], [], {}
    lists = {mod.label_value('M_shrtblkr'), mod.label_value('M_shrtblkrdl')}
    for name in ('__blk186#wnshort_t', '__blk186#wnmed_t', '__blk186#wnlong_t'):
        table = mod.label_value(name)
        roster = []
        for character in range(9):
            start = read(table + 32 * character, 4)
            if start in layouts:
                roster.append(layouts[start])
                continue
            entry, first = start, len(matches)
            for _ in range(26 * 26 + 1):
                own, opponent = struct.unpack('<bb', read(entry, 2).to_bytes(2, 'little'))
                if own >= 26 or opponent >= 26:
                    raise ValueError(f'unknown drone mode pair at {entry:08X}')
                choices = read(entry + 16, 4)
                lists.add(choices)
                matches.append((own, opponent, choices))
                if own < 0 and opponent < 0:
                    break
                entry += 48
            else:
                raise ValueError(f'drone mode table lacks a default at {start:08X}')
            layouts[start] = (start, first, len(matches) - first)
            roster.append(layouts[start])
        distances.append((table, roster))
    options, scripts = [], []
    for address in sorted(lists):
        last = signed(read(address, 2), 16)
        if last == -32768:
            raise ValueError(f'invalid drone choice count at {address:08X}')
        options.append((address, last, len(scripts)))
        scripts.extend(read(address + 16 + 32 * i, 4) for i in range(abs(last) + 1))
    return distances, matches, options, scripts


def fighter_tables(mod, read):
    charge = mod.label_value('__blk389#wres_t')
    combo = mod.label_value('__blk412#wres_t')
    taunt = mod.label_value('__blk541#taunt_t')
    charges = []
    for index in range(18):
        address = read(charge + 32 * index, 4)
        if not address:
            if index not in (14, 15):
                raise ValueError(f'no drone charge for slot {index}')
            charges.append((0, 0, 0))
        else:
            charges.append((address, signed(read(address, 2), 16), signed(read(address + 16, 2), 16)))
    return (charge, charges), (combo, [read(combo + 32 * i, 4) for i in range(9)]), (
        taunt, [read(taunt + 32 * i, 4) for i in range(9)])


def steps(mod, rom, kind, code_sites, resumes):
    read = reader(rom, kind)
    _, _, _, scripts = selection_tables(mod, read)
    (_, charges), (_, combos), _ = fighter_tables(mod, read)

    roots = {mod.label_value(name) for name in (
        'slhtoss', 'drn_enterring', 'drn_opinair', 'drn_oprun', 'drn_roll', 'drn_inair',
        'drn_ontb', 'drn_run', 'drn_combo', 'drn_seekclose', 'drn_oppdead')}
    roots.update(scripts)
    roots.update(combos)
    roots.update(address + 32 for address, _, _ in charges if address)
    roots.update(resumes)
    roots.update(address - 16 for address in code_sites)

    calls = {mod.label_value('drone_chrg'): 'charge', mod.label_value('drone_chkrun'): 'check_run'}
    call_sites = {mod.pc_of(st) for st in mod.stmts if str(st.loc).lower().endswith('>ds_call:1')}
    roots.update(call_sites)
    pending, decoded = sorted(roots), {}
    while pending:
        address = pending.pop()
        if address in decoded:
            continue
        word = read(address, 2)
        next_word, first, second = address + 16, 0, 0
        if word < 0x8000:
            action = 'input'
            first = word
            second = signed(read(next_word, 2), 16)
            next_word += 16
            if second > 0:
                pending.append(next_word)
        elif word & 0x4000:
            action = 'pause'
            first = (word << 18) & 0xffffffff
            pending.append(next_word)
        elif word == 0x8000 and next_word in code_sites:
            action = 'code'
            first = next_word
        elif word in (0x8001, 0x8003, 0x8004):
            action = {0x8001: 'seek', 0x8003: 'wait', 0x8004: 'abort_on_block'}[word]
            pending.append(next_word)
        elif word in (0x8002, 0x8005, 0x8007):
            first = read(next_word, 4)
            next_word += 32
            if word == 0x8002:
                if first != mod.label_value('sklrep_t'):
                    raise ValueError(f'unknown repeat probability table at {first:08X}')
                action = 'abort_by_skill'
                pending.append(next_word)
            elif word == 0x8005:
                action = calls.get(first)
                if address not in call_sites or not action:
                    raise ValueError(f'drone call at {address:08X} has unknown target {first:08X}')
                pending.append(next_word)
                if action == 'check_run':
                    if read(next_word, 2) >= 0x8000:
                        raise ValueError(f'drone run check at {address:08X} cannot skip its input pair')
                    pending.append(next_word + 32)
            else:
                action = 'jump'
                pending.append(first)
        elif word == 0x8006:
            action = 'random_jump'
            first = signed(read(next_word, 2), 16)
            second = read(next_word + 16, 4)
            next_word += 48
            pending.extend((next_word, second))
        else:
            raise ValueError(f'unknown drone command {word:04X} at {address:08X}')
        decoded[address] = action, next_word, first, second
    return [(address, *decoded[address]) for address in sorted(decoded)]


def tables_header(mod, rom, kind):
    read = reader(rom, kind)
    distances, matches, options, scripts = selection_tables(mod, read)
    charge, combo, taunt = fighter_tables(mod, read)
    rule_symbols = (
        ('Getup', '__blk186#getup_t', 30), ('Block', '__blk186#blkbase_t', 30),
        ('Misses', '__blk186#blkatk_t', 10), ('Hold', 'sklhhdly_t', 30),
        ('Reversal', 'sklhrdly_t', 30), ('Repeat', 'sklrep_t', 30),
    )

    def address(value):
        return f'0x{value:08X}u'

    def row(fields):
        return '{' + ', '.join(map(str, fields)) + '}'

    def array(declaration, rows):
        return declaration + ' = {\n    ' + ',\n    '.join(rows) + '\n};\n'

    lines = ['// Generated from DRONE.ASM by xgen.py. Do not edit.']
    lines.append(array('constexpr DroneModeTable kDroneModeTables[][9]', (
        row(row((address(start), first, count)) for start, first, count in roster) for _, roster in distances)))
    lines.append(array('constexpr uint32_t kDroneDistanceSources[]', (address(table) for table, _ in distances)))
    lines.append(array('constexpr DroneModeMatch kDroneModeMatches[]',
                       (row((own, opponent, address(choices))) for own, opponent, choices in matches)))
    lines.append(array('constexpr DroneOptions kDroneOptions[]',
                       (row((address(start), last, first)) for start, last, first in options)))
    lines.append(array('constexpr uint32_t kDroneOptionScripts[]', map(address, scripts)))
    lines.append(f'constexpr uint32_t kDroneChargeSource = {address(charge[0])};')
    lines.append(array('constexpr DroneCharge kDroneCharges[]',
                       (row((address(start), buttons, delay)) for start, buttons, delay in charge[1])))
    for name, table in [('Combo', combo), ('Taunt', taunt)]:
        lines.append(f'constexpr uint32_t kDrone{name}Source = {address(table[0])};')
        lines.append(array(f'constexpr uint32_t kDrone{name}[]', map(address, table[1])))
    rules = []
    for name, symbol, count in rule_symbols:
        start = mod.label_value(symbol)
        values = [signed(read(start + 16 * i, 2), 16) for i in range(count)]
        lines.append(array(f'constexpr int16_t kDrone{name}Rule[]', map(str, values)))
        rules.append(row((address(start), f'kDrone{name}Rule', count)))
    lines.append(array('constexpr DroneRuleTable kDroneRules[]', rules))
    return '\n'.join(lines)


def header(rows):
    lines = ['// Generated from DRONE.ASM by xgen.py. Do not edit.',
             'constexpr DroneStep kDroneSteps[] = {']
    for address, action, next_word, first, second in rows:
        lines.append(f'    {{0x{address:08X}u, DroneAction::{action}, 0x{next_word:08X}u, '
                     f'0x{first & 0xffffffff:08X}u, 0x{second & 0xffffffff:08X}u}},')
    return '\n'.join([*lines, '};', ''])
