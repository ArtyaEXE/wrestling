"""Check the field recognizer boundaries and execute each specialized entry against the reference."""
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'xlat'))
from xmoves import K, animation_loop_action, emit_field_rule, field_rule_programs, indirect_actions, wrestler_field_action


def check_recognizer():
    flags = {(0x660, 0x200): 'mode', (0x780, 0x10): 'control'}
    velocities = {0x2d0: 'x', 0x310: 'z'}
    ret = (K['RETS'], 0, 0, 0, 0, 0)
    load = (K['LD'], 1, 13, 0, 0x660, 0)
    store = (K['ST'], 1, 13, 0, 0x660, 0)
    put = (K['ST'], 0, 13, 1, 0x310, 0)
    immediate = (K['MOVI'], 0, 0, 0, 0xfffb0000, 0)
    bodies = [[load, (K[k], 1, 0, 0, 0x200, 0), store, ret] for k in ('ORI', 'ANDNI')]
    bodies.append([immediate, put, ret])
    for body in bodies:
        assert wrestler_field_action(body, flags, velocities)
        assert wrestler_field_action(body[:-1], flags, velocities) is None
        assert wrestler_field_action([*body[:-1], immediate, ret], flags, velocities) is None
        # Change the store independently of its input: scratch register, wrestler base, field width or field.
        for index, delta in [(1, 1), (2, -1), (3, 1), (4, 16)]:
            changed = list(body[-2])
            changed[index] = (changed[index] + delta) % 2 if index == 3 else changed[index] + delta
            assert wrestler_field_action([*body[:-2], tuple(changed), ret], flags, velocities) is None
    for load, modify, store, ret in bodies[:2]:
        for index, replacement in [(0, K['XORI']), (1, 14), (4, 0x10)]:
            changed = list(modify)
            changed[index] = replacement
            assert wrestler_field_action([load, tuple(changed), store, ret], flags, velocities) is None


def check_animation_loop():
    counter, mode, status = 0x850, 0x660, 0x200
    target = 0x1000
    load = (K['LD'], 1, 13, 0, mode, 0)
    store = (K['ST'], 1, 13, 0, mode, 0)
    ret = (K['RETS'], 0, 0, 0, 0, 0)
    breakout = [load, (K['ORI'], 1, 0, 0, status, 0), store, ret]
    exits = {target: ('prog', 0, breakout)}
    body = [(K['LD'], 0, 13, 0, counter, 0), (K['INC'], 0, 0, 0, 0, 0),
            (K['ST'], 0, 13, 0, counter, 0), (K['CMPI'], 0, 0, 0, 2, 0),
            (K['JCC'], 7, 0, 0, target, 0), load, (K['ANDNI'], 1, 0, 0, status, 0), store, ret]
    def recognize(seq, targets):
        return animation_loop_action(seq, targets, counter, mode, status)

    assert recognize(body, exits) == 'advance_animation_loop<2>'
    for pos, field, value in [(0, 4, mode), (1, 0, K['DEC']), (2, 3, 1), (3, 4, 4),
                              (4, 1, 5), (4, 4, 0x1010), (6, 4, status + 1)]:
        altered = list(body)
        step = list(altered[pos])
        step[field] = value
        altered[pos] = tuple(step)
        assert recognize(altered, exits) is None
    for wrong_exit in [('chain', 0, breakout), ('prog', 0, body[5:]), ('prog', 0, breakout[:-1])]:
        assert recognize(body, {target: wrong_exit}) is None


def check_indirect_actions():
    table, continuation = 0xffa01be0, 0x430
    call = (K['CALLR'], 0, 0, 0, 0, 0)
    shift = (K['SLL'], 0, 0, 0, 5, 0)
    add = (K['ADDI'], 0, 0, 0, table, 0)
    load = (K['LD'], 0, 0, 1, 0, 0)
    resume = (K['LD'], 0, 13, 1, continuation, 0)
    buttons = {table}
    assert indirect_actions([shift, add, load, call], buttons, continuation) == [
        (K['BUTTON_ACTION'], 0, 0, 0, table, 0)]
    assert indirect_actions([resume, call], buttons, continuation) == [(K['WAIT_ANIMATION'], 0, 0, 0, 0, 0)]

    for body, known_tables in [
        ([shift, add, load, call], set()),
        ([(K['SLL'], 0, 0, 0, 4, 0), add, load, call], buttons),
        ([shift, add, (K['LD'], 0, 0, 0, 0, 0), call], buttons),
        ([(K['LD'], 0, 13, 1, continuation + 0x20, 0), call], buttons),
        ([resume, (K['CALLR'], 1, 0, 0, 0, 0)], buttons),
    ]:
        try:
            indirect_actions(body, known_tables, continuation)
        except ValueError:
            continue
        raise AssertionError(f'indirect call should remain unresolved: {body}')


def check_field_rules():
    leaf, branch, cycle, outside, effect = 1, 2, 3, 4, 5
    ret = (K['RETS'], 0, 0, 0, 0, 0)
    programs = {leaf: ('prog', 0, [ret]),
                branch: ('prog', 0, [(K['JCC'], 10, 0, 0, leaf, 0), ret]),
                cycle: ('prog', 0, [(K['JUMP'], 0, 0, 0, cycle, 0)]),
                outside: ('prog', 0, [(K['JUMP'], 0, 0, 0, 6, 0)]),
                effect: ('prog', 0, [(K['ANIM'], 0, 0, 0, 0, 0), ret])}
    assert field_rule_programs(programs) == {leaf, branch}
    local_write = [(K['MOVI'], 0, 0, 0, 42, 0), (K['ST'], 0, 13, 0, 0x660, 0), ret]
    source = emit_field_rule('fixture', local_write)
    assert 'a13 = c->r[A13]' in source and 'c->r[A0] = a0' in source
    assert 'a0 = c->r[A0]' not in source


def main():
    check_recognizer()
    check_animation_loop()
    check_indirect_actions()
    check_field_rules()
    source = Path(sys.argv[1]).read_text(encoding='utf8')
    table = re.search(r'const Prog kProgs\[\] = \{(.*?)\};', source, re.S)[1]
    records = re.findall(r'\{0x([0-9A-F]+)u, \d+, 0, 0, true, -1, (change_move_flag|set_move_velocity)<([^>]+)>\}', table)
    counts = Counter('velocity' if name == 'set_move_velocity' else args.split('::')[-1]
                     for _, name, args in records)
    if counts != {'set': 29, 'clear': 9, 'velocity': 19}:
        raise ValueError(f'unexpected generated field actions: {counts}')
    loops = re.findall(r'\{0x([0-9A-F]+)u, \d+, 0, 0, true, -1, advance_animation_loop<(\d+)>\}', table)
    if Counter(limit for _, limit in loops) != {'2': 5, '3': 12}:
        raise ValueError(f'unexpected animation loop entries: {loops}')
    rules = re.findall(r'\{0x([0-9A-F]+)u, \d+, 0, 0, (?:true|false), -1, move_fields_[0-9A-F]+\}', table)
    if len(rules) != 168:
        raise ValueError(f'unexpected generated field rules: {len(rules)}')
    subprocess.run([sys.argv[2], *(addr for addr, _, _ in records), *(addr for addr, _ in loops),
                    *(f'rule:{addr}' for addr in rules)], check=True)
    chains = re.search(r'const Chain kChains\[\] = \{(.*?)\};', source, re.S)[1]
    exits = re.findall(r'\{0x([0-9A-F]+)u, \d+, \d+, \d+, 0x([0-9A-F]+)u\}', chains)
    if not exits:
        raise ValueError('missing JJXM chains')
    subprocess.run([sys.argv[3], *(f'{addr}:{end}' for addr, end in exits)], check=True)


if __name__ == '__main__':
    main()
