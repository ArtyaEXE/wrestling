"""Recover complete drone command streams from the assembled selection and script tables."""
import struct

import xasm


def steps(mod, rom, kind, code_sites, resumes):
    def read(address, width):
        offset = (address - xasm.IMAGE_BASE) // 8
        if address % 8 or offset < 0 or kind[offset:offset + width] != bytes([2]) * width:
            raise ValueError(f'drone script expects {width} data bytes at {address:08X}')
        return int.from_bytes(rom[offset:offset + width], 'little')

    def slot(entry, index):
        return read(entry + 32 * index, 4)

    def signed(word, width):
        high = 1 << (width - 1)
        return (word ^ high) - high

    lists = {mod.label_value(name) for name in ('M_shrtblkr', 'M_shrtblkrdl')}
    for name in ('__blk186#wnshort_t', '__blk186#wnmed_t', '__blk186#wnlong_t'):
        table = mod.label_value(name)
        for character in range(9):
            entry = slot(table, character)
            for _ in range(26 * 26 + 1):
                own, opponent = struct.unpack('<bb', read(entry, 2).to_bytes(2, 'little'))
                if own >= 26 or opponent >= 26:
                    raise ValueError(f'unknown drone mode pair at {entry:08X}')
                lists.add(read(entry + 16, 4))
                if own < 0 and opponent < 0:
                    break
                entry += 48
            else:
                raise ValueError(f'drone mode table lacks a default at {entry:08X}')

    roots = {mod.label_value(name) for name in (
        'slhtoss', 'drn_enterring', 'drn_opinair', 'drn_oprun', 'drn_roll', 'drn_inair',
        'drn_ontb', 'drn_run', 'drn_combo', 'drn_seekclose', 'drn_oppdead')}
    for choices in lists:
        last = abs(signed(read(choices, 2), 16))
        roots.update(slot(choices + 16, i) for i in range(last + 1))
    roots.update(slot(mod.label_value('__blk412#wres_t'), i) for i in range(9))
    roots.update(slot(mod.label_value('__blk389#wres_t'), i) + 32 for i in range(18)
                 if i not in (14, 15))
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


def header(rows):
    lines = ['// Generated from DRONE.ASM by xgen.py. Do not edit.',
             'constexpr DroneStep kDroneSteps[] = {']
    for address, action, next_word, first, second in rows:
        lines.append(f'    {{0x{address:08X}u, DroneAction::{action}, 0x{next_word:08X}u, '
                     f'0x{first & 0xffffffff:08X}u, 0x{second & 0xffffffff:08X}u}},')
    return '\n'.join([*lines, '};', ''])
