"""Check the field recognizer boundaries and execute each specialized entry against the reference."""
from collections import Counter
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'xlat'))
import xasm
from xmoves import (Code, K, KINDS, MODULES, SEQ_OWNER, animation_loop_action, block_action_rows, button_tables,
                    emit_field_rule, emit_move_flow, field_rule_programs, header, indirect_actions, move_symbols,
                    saved_move_effect, wrestler_field_action)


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


def check_flow_lowering():
    def step(op, r=0, s=0, fld=0, x=0, y=0):
        return K[op], r, s, fld, x, y

    body = [step('MOVI', x=7), step('ANIM'), step('SOUND'), step('SOUND'),
            step('JCC', r=7, x=0x1000), step('PUSH1'), step('PULL1', r=1), step('RETS')]
    source = emit_move_flow('fixture', body)
    assert source.index('c->r[A0] = a0') < source.index('start_move_animation')
    assert source.rindex('play_move_cue') < source.rindex('publish_leap_height') < source.index('return End::Jump')
    assert 'next = 0x00001000u' in source and 'run_move' not in source
    assert 'gsp_push(c, c->r[A0])' in source and 'c->r[A1] = gsp_pop(c)' in source
    assert 'return End::Rets;' in source
    calls = [step('CALL', x=0x1000), step('CALL', x=0x2000), step('RETS')]
    bindings = {0x1000: 'call_cpp<known_routine>', 0x2000: 'call_cpp<other_routine>'}
    source = emit_move_flow('calls', calls, bindings)
    assert source.count('hit(p_call);') == 2
    assert 'if (!call_cpp<known_routine>(c)) return End::Stopped;' in source
    assert 'if (!call_cpp<other_routine>(c)) return End::Stopped;' in source
    del bindings[0x2000]
    try:
        emit_move_flow('unbound_call', calls, bindings)
    except ValueError as error:
        assert 'no C++ entry for 00002000' in str(error)
    else:
        raise AssertionError('an unbound static move call was emitted')
    # A leaf that answers in the carry: its result is a local, and the stop stays its own outcome.
    # TMS34010 cc8 tests the carry set (cond's case 8), cc9 the clear one.
    pin = [step('CALL', x=0x1000), step('JCC', r=8, x=0x2000), step('RETS')]
    source = emit_move_flow('pin', pin, {0x1000: 'call_move_leaf<ck_teammate_pin>'})
    assert 'bool teammate_pinned;' in source, source
    assert 'if (!call_move_leaf<ck_teammate_pin>(c, teammate_pinned)) return End::Stopped;' in source, source
    assert 'if (teammate_pinned)' in source and 'cond(c' not in source, source
    pin[1] = step('JCC', r=9, x=0x2000)
    source = emit_move_flow('pin', pin, {0x1000: 'call_move_leaf<ck_teammate_pin>'})
    assert 'if (!teammate_pinned)' in source and 'cond(c' not in source, source
    # A bare routine takes the answer the same way, and a leaf that answers in Z maps cc11/cc10.
    attached = [step('CALL', x=0x1000), step('JCC', r=11, x=0x2000), step('RETS')]
    source = emit_move_flow('attached', attached, {0x1000: 'call_move_without_frame<keep_attached>'})
    assert 'bool still_attached;' in source, source
    assert 'if (!call_move_without_frame<keep_attached>(c, still_attached)) return End::Stopped;' in source, source
    assert 'if (still_attached)' in source and 'cond(c' not in source, source
    attached[1] = step('JCC', r=10, x=0x2000)
    source = emit_move_flow('attached', attached, {0x1000: 'call_move_without_frame<keep_attached>'})
    assert 'if (!still_attached)' in source and 'cond(c' not in source, source
    reversal = [step('CALL', x=0x1000), step('JCC', r=9, x=0x2000), step('RETS')]
    source = emit_move_flow('reversal', reversal, {0x1000: 'check_move_hold_reversal'})
    assert 'bool reversed;' in source and 'if (!reversed)' in source and 'cond(c' not in source, source
    # The combo meter answers in the signed GE: cc4, the caller's "below the threshold", is its negation.
    combo = [step('CALL', x=0x1000), step('JCC', r=4, x=0x2000), step('RETS')]
    source = emit_move_flow('combo', combo, {0x1000: 'call_move_without_frame<check_combo_meter>'})
    assert 'bool reached;' in source and 'if (!reached)' in source and 'cond(c' not in source, source
    combo[1] = step('JCC', r=5, x=0x2000)
    source = emit_move_flow('combo', combo, {0x1000: 'call_move_without_frame<check_combo_meter>'})
    assert 'if (reached)' in source and 'cond(c' not in source, source
    # The roll succeeds when its subtraction has no borrow and is not zero: cc2 is the failure, equality included.
    roll = [step('CALL', x=0x1000), step('JCC', r=2, x=0x2000), step('RETS')]
    source = emit_move_flow('roll', roll, {0x1000: 'roll_move_chance'})
    assert 'bool success;' in source and 'if (!success)' in source and 'cond(c' not in source, source
    roll[1] = step('JCC', r=3, x=0x2000)
    source = emit_move_flow('roll', roll, {0x1000: 'roll_move_chance'})
    assert 'if (success)' in source and 'cond(c' not in source, source
    # A local handler answers in the carry; the caller receives it as a local.
    local = [step('CALL', x=0x1000), step('JCC', r=8, x=0x2000), step('RETS')]
    source = emit_move_flow('local', local, {0x1000: 'call_local_move<move_flow_DEADBEEF>'})
    assert 'bool alternative;' in source, source
    assert 'if (!call_local_move<move_flow_DEADBEEF>(c, alternative)) return End::Stopped;' in source, source
    assert 'if (alternative)' in source and 'cond(c' not in source, source


def check_direct_calls(asm, source):
    flows = {}
    assert header(asm, native_flows=flows)[0] == source
    bodies = {name: body for name, body in flows.values()}
    targets = Counter(x for body in bodies.values() for k, _, _, _, x, _ in body if k == K['CALL'])
    assert (sum(targets.values()), len(targets)) == (365, 51), targets
    assert 'call_move_routine(c, 0x' not in source
    generated = {}
    for _name, _body in re.findall(r'End (move_flow_[0-9A-F]+)(?:_body)?\([^;\n]+\)\n\{\n(.*?)\n\}', source, re.S):
        if len(_body) > len(generated.get(_name, '')): generated[_name] = _body
    for name, body in bodies.items():
        emitted = re.findall(r'    if \(!(call_cpp<.+>|call_move_leaf<.+>|call_move_without_frame<.+>|call_local_move<.+>|'
                             r'play_sound_effect_answer|change_anim1a_answer|restore_human_control|roll_move_chance|check_move_eight_on_one|check_move_hold_reversal|'
                             r'stop_generated_endless_sound|send_move_rope_command|attempt_move_turnbuckle|walk_move_answer|set_wrestler_xflip_answer|request_salt_bucket_answer|request_impact_answer|get_health_both|move_comment_answer|get_foreground_palette_answer|walk_move|bounce_move)\(c(?:, \w+, \w+|, \w+|, {}, 1, std::ref\(\w+\)|, {}, 1, [\w:]+::[\w:]+, std::ref\(\w+\))?\)\)',
                             generated[name])
        original = [x for k, _, _, _, x, _ in body if k == K['CALL']]
        assert len(emitted) == len(original), (name, emitted, original)
        for target, call in zip(original, emitted):
            if target in flows:
                assert call == f'call_local_move<{flows[target][0]}>', (name, target, call)
    for target, count in {'call_move_without_frame<get_opp_plyrmode>': 78,
                          'call_move_without_frame<get_opp_process>': 16,
                          'stop_generated_endless_sound': 54,
                          'send_move_rope_command': 2, 'bounce_move': 8}.items():
        assert source.count(f'if (!{target}(c)) return End::Stopped;') == count, target
    assert len(re.findall(r'if \(!walk_move_answer\(c, walk_carry_\d+\)\) return End::Stopped;', source)) > 0
    # SETMODE-style answers: every human-control call names its carry answer, not only the ones a JCC reads.
    assert len(re.findall(r'if \(!restore_human_control\(c, human_control_\d+\)\) return End::Stopped;', source)) == 24
    assert len(re.findall(r'if \(!call_move_leaf<set_target_offsets>\(c, target_offsets_\d+\)\) return End::Stopped;', source)) == 9
    # The calls whose answer the next test reads: their game result is a local of the flow, the stop is separate.
    for call, count in {
            'if (!call_move_leaf<ck_teammate_pin>(c, teammate_pinned)) return End::Stopped;': 16,
            'if (!call_move_leaf<raisearm_check>(c, raise_arm)) return End::Stopped;': 16,
            'if (!call_move_without_frame<can_pin>(c, pin_queued)) return End::Stopped;': 16,
            'if (!call_move_without_frame<ck_ignore>(c, ignored)) return End::Stopped;': 16,
            'if (!call_move_without_frame<keep_attached>(c, still_attached)) return End::Stopped;': 8,
            'if (!check_move_hold_reversal(c, reversed)) return End::Stopped;': 16,
            'if (!attempt_move_turnbuckle(c, climbing)) return End::Stopped;': 8,
            'if (!get_health_both(c, has_health, has_health_carry)) return End::Stopped;': 1,
            'if (!call_move_without_frame<check_combo_meter>(c, reached)) return End::Stopped;': 2,
            'if (!check_move_eight_on_one(c, eight_on_one)) return End::Stopped;': 1,
            'if (!roll_move_chance(c, success)) return End::Stopped;': 1}.items():
        assert source.count(call) == count, call
    local_answers = re.findall(r'if \(!call_local_move<.+>\(c, alternative\)\) return End::Stopped;', source)
    assert len(local_answers) == 8, local_answers
    print('365 static CALLs use direct C++ entries across 51 destinations')


def check_block_actions(asm, source, rom):
    section = re.search(r'constexpr BlockActions kBlockActions\[\] = \{(.*?)\};', source, re.S)[1]
    rows = [tuple(int(value, 16) for value in re.findall(r'0x([0-9A-F]+)u', row))
            for row in re.findall(r'\{([^}]+)\}', section)]
    programs = {int(address, 16) for address in re.findall(r'^    \{0x([0-9A-F]+)u, \d+, (?:true|false),', source, re.M)}
    tables = button_tables(asm)
    assert len(rows) == len(MODULES)
    assert rows == list(block_action_rows(asm, programs, tables))
    for _, idle, push, mask in rows:
        table, = (address for address, targets in tables.items() if set(targets) == {idle, push})
        slots = struct.unpack_from('<32I', rom, (table - xasm.IMAGE_BASE) // 8)
        assert slots == tuple(push if mask & (1 << index) else idle for index in range(32))
    tables[table][1] = 0
    try:
        list(block_action_rows(asm, programs, tables))
    except ValueError as error:
        assert 'unsupported action' in str(error)
    else:
        raise AssertionError('an unknown block action was accepted')
    print(f'{32 * len(rows)} block actions match ROM data, unknown action rejected')


def check_saved_calls(asm, source, executable):
    effects = {
        'ROUND_AWARD': ('award', 'award_round_for_move', 'round_award', 9, 8),
        'HOLD_REVERSAL': ('reversal', 'announce_move_reversal', 'DO_REVERSAL_MESS', 8, 8),
        'ATTACH_PUPPET': ('puppet', 'attach_move_puppet_answer', 'hit_puppet_even_if_dead', 1, 1),
        'RESTART_HIT_ANIMATION': ('animation', 'restart_move_hit_animation', 'change_anim1a', 1, 1),
        'CHECK_LINKED_HEALTH': ('health', 'check_move_link_health_answer', 'get_health', 2, 1),
    }
    emitted = {name: len(re.findall(r'\b' + name + r'\(c', source))
               for name in ('gsp_push', 'gsp_pop', *(row[1] for row in effects.values()))}
    expected = {'gsp_push': 0, 'gsp_pop': 0, **{row[1]: row[3] for row in effects.values()}}
    assert emitted == expected, emitted

    symbols = move_symbols(asm)
    counts = Counter()
    cases = []
    for module in asm.modules:
        name = module.name.upper()
        if name not in MODULES and name.split('SEQ', 1)[0] not in SEQ_OWNER:
            continue
        code = Code(module)
        for i, (begin, statement) in enumerate(code.ins):
            if statement.arg[0] not in ('move', 'mmtm'):
                continue
            effect = saved_move_effect(code, i, symbols)
            if effect is None:
                continue
            step, length = effect
            kind = KINDS[step[0]]
            counts[kind] += 1
            case, _, call, _, _ = effects[kind]
            assert saved_move_effect(code, i, {**symbols, call: symbols[call] + 16}) is None
            # The reference stops at the call's return block. Its first instructions are the pulls.
            restore = i + length - (2 if kind == 'ROUND_AWARD' else 1)
            if case in ('puppet', 'health'):
                # The preceding operand load starts the original block that contains the save.
                begin = code.ins[i - 1][0]
            cases.extend((case, f'{begin:x}', f'{code.ins[restore][0]:x}', f'{step[4]:x}'))
    assert counts == {kind: row[4] for kind, row in effects.items()}, counts
    subprocess.run([executable, '--saved-calls', *cases], check=True)


def main():
    check_recognizer()
    check_animation_loop()
    check_indirect_actions()
    check_field_rules()
    check_flow_lowering()
    source_path = Path(sys.argv[1])
    source = source_path.read_text(encoding='utf8')
    remaining = source.count('cond(c, ')
    if remaining:
        raise ValueError(f'unexpected remaining cond sites: {remaining}')
    table = re.search(r'const Prog kProgs\[\] = \{(.*?)\};', source, re.S)[1]
    records = re.findall(r'\{0x([0-9A-F]+)u, \d+, true, -1, (change_move_flag|set_move_velocity)<([^>]+)>\}', table)
    counts = Counter('velocity' if name == 'set_move_velocity' else args.split('::')[-1]
                     for _, name, args in records)
    if counts != {'set': 29, 'clear': 9, 'velocity': 19}:
        raise ValueError(f'unexpected generated field actions: {counts}')
    loops = re.findall(r'\{0x([0-9A-F]+)u, \d+, true, -1, advance_animation_loop<(\d+)>\}', table)
    if Counter(limit for _, limit in loops) != {'2': 5, '3': 12}:
        raise ValueError(f'unexpected animation loop entries: {loops}')
    rules = re.findall(r'\{0x([0-9A-F]+)u, \d+, (?:true|false), -1, move_fields_[0-9A-F]+\}', table)
    if len(rules) != 168:
        raise ValueError(f'unexpected generated field rules: {len(rules)}')
    compiled = re.findall(r', nullptr, move_flow_[0-9A-F]+\}', table)
    if len(compiled) != 489 or 'kSteps' in source:
        raise ValueError(f'unexpected compiled move flow coverage: {len(compiled)}')
    root = Path(xasm.ROOT)
    asm = xasm.assemble(orig=str(root / 'third_party/orig'), gen=str(source_path.parent / 'gen'),
                        extras=str(root / 'tools/xlat/fixes.txt'))
    check_direct_calls(asm, source)
    check_block_actions(asm, source, (source_path.parent / 'rom.bin').read_bytes())
    check_saved_calls(asm, source, sys.argv[2])
    subprocess.run([sys.argv[2], *(addr for addr, _, _ in records), *(addr for addr, _ in loops),
                    *(f'rule:{addr}' for addr in rules)], check=True)
    chains = re.search(r'const Chain kChains\[\] = \{(.*?)\};', source, re.S)[1]
    exits = re.findall(r'\{0x([0-9A-F]+)u, \d+, \d+, \d+, 0x([0-9A-F]+)u\}', chains)
    if not exits:
        raise ValueError('missing JJXM chains')
    subprocess.run([sys.argv[3], *(f'{addr}:{end}' for addr, end in exits)], check=True)


if __name__ == '__main__':
    main()
