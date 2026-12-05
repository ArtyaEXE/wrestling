"""Our code generator (T3): the assembled original (xasm.py) -> C++ for the engine's core, one function per module.

    python tools/xlat/xgen.py [--extras FILE] [--natives FILE] [--out DIR] [--check-entries REF_C_DIR]

The contract with the runtime (engine/src/machine/cpu/gsp.h): each module function runs from c->pc
until control leaves the module; a block starts at every entry point with GSP_ENTER(c, addr, instructions in the
block) (and GSP_NATIVE for the entries in the natives list); jumps inside the module are gotos, everything else sets
c->pc and returns to the dispatcher. The block boundaries decide where a time slice can stop, so they follow the
reference exactly (checked with --check-entries against the reference's generated C).

Entry points: every label on an instruction; the instruction after a jump, call, return, trap or DSJ; code addresses
stored in data or taken by MOVI (process start addresses).
"""
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xasm  # noqa: E402
import xdrone  # noqa: E402
import xmoves  # noqa: E402

ROOT = xasm.ROOT

TRANSFER = re.compile(r'^(j[ar]\w*|dsj\w*|call\w*|rets|reti|trap|jump|exgpc|emu)$')


def code_of(asm):
    """{module: [(addr, stmt)]} instructions in address order, and {addr: (module, stmt)}."""
    by_mod, at = {}, {}
    for mod in asm.modules:
        ins = sorted(((mod.pc_of(st), st) for st in mod.stmts if st.kind == 'insn'), key=lambda x: x[0])
        if ins:
            by_mod[mod] = ins
            for a, st in ins:
                at[a] = (mod, st)
    return by_mod, at


def animation_commands(asm, module_name, first_label, end_label):
    """Read a bounded animation command table from assembled data."""
    module = next(m for m in asm.modules if m.name == module_name)
    start = module.label_value(first_label)
    end = module.label_value(end_label)
    instructions = {module.pc_of(stmt) for stmt in module.stmts if stmt.kind == 'insn'}
    values = {}
    for stmt in module.stmts:
        if stmt.kind != 'data':
            continue
        pc = module.pc_of(stmt)
        if not start <= pc < end:
            continue
        for (offset, width, target), operand in zip(xasm.data_bytes(module, stmt), stmt.arg[1]):
            if width != 32 or target not in instructions or not module.relocatable(operand, stmt.idx):
                raise ValueError(f'Invalid {module_name} animation command operand at {pc + offset:08X}')
            values[pc + offset] = (operand.strip().casefold(), target)
    addresses = range(start, end, 32)
    if end <= start or (end - start) % 32 or set(addresses) != set(values):
        raise ValueError(f'{module_name} animation command table is missing a slot or has a partial slot')
    return [values[address] for address in addresses]


def fighter_animation_commands(asm):
    return animation_commands(asm, 'anim', '__blk185#ani_commands', '__blk185#ani_commands_end')


def particle_animation_commands(asm):
    return animation_commands(asm, 'special', '__blk574#ani_commands', '_asp_zip')


def script_code_operands(asm, command):
    """Collect the actual label and bit address of each assembled script call operand."""
    _, instructions = code_of(asm)
    operands = []
    for module in asm.modules:
        for index, stmt in enumerate(module.stmts):
            if stmt.kind != 'data' or not any(part.strip().upper() == command for part in stmt.arg[1]):
                continue
            pc = module.pc_of(stmt)
            if stmt.arg[0] != '.word' or len(stmt.arg[1]) != 1 or index + 1 >= len(module.stmts):
                raise ValueError(f'Invalid {command} word at {pc:08X}')
            operand = module.stmts[index + 1]
            if (operand.kind != 'data' or operand.arg[0] != '.long' or len(operand.arg[1]) != 1
                    or module.pc_of(operand) != pc + 16):
                raise ValueError(f'Invalid {command} operand at {pc:08X}')
            label = operand.arg[1][0]
            _, width, target = next(iter(xasm.data_bytes(module, operand)))
            if width != 32 or target not in instructions or not module.relocatable(label, operand.idx):
                raise ValueError(f'{command} at {pc:08X} does not point at code')
            operands.append((pc, label, target))
    return operands


def particle_code_operands(asm):
    return script_code_operands(asm, 'ASP_CODE')


def crowd_animation_commands(asm):
    module = next(m for m in asm.modules if m.name == 'crowd')
    table = animation_commands(asm, 'crowd', '__blk5#cani_commands', '__blk5#_CODE')
    rules = (
        ('CANI_GOTO', '_goto'), ('CANI_RNDWAIT', '_rndwait'), ('CANI_END', '_end_anim'),
        ('CANI_CODE', '_code'), ('CANI_REPEAT', '_random_repeat'), ('CANI_SHOULD_REPEAT', '_should_we_we_repeat'),
    )
    if len(rules) != len(table):
        raise ValueError('CANI command table size changed')
    result = []
    for number, ((command, handler), (label, address)) in enumerate(zip(rules, table)):
        if module.eval_expr(command, 0) != (0x8000 | number) or label != '__blk5#' + handler:
            raise ValueError(f'{command} no longer selects {handler}')
        result.append((command, label, address))
    return result


def crowd_continuations(asm):
    sites = {
        ('AWARD.ASM', 1956): 'pin_flash', ('HSTD.ASM', 485): 'score_shadow',
        ('LIFEBAR.ASM', 662): 'combo_flash', ('LIFEBAR.ASM', 695): 'second_wind',
        ('LIFEBAR.ASM', 4388): 'icon_glow', ('LIFEBAR.ASM', 4463): 'icon_sparkle',
        ('LIFEBAR.ASM', 4631): 'perfect', ('LIFEBAR.ASM', 4662): 'double_bonus',
        ('LIFEBAR.ASM', 4697): 'back_flash', ('LIFEBAR.ASM', 4807): 'start_sparkle',
        ('LIFEBAR.ASM', 4916): 'timeout_banner', ('LIFEBAR.ASM', 4987): 'disqual_banner',
        ('PROGRESS.ASM', 1175): 'camera_flash', ('PROGRESS.ASM', 1242): 'crowd_flash',
        ('PROGRESS.ASM', 1337): 'jason', ('PROGRESS.ASM', 1389): 'tony', ('PROGRESS.ASM', 1442): 'vogel',
        ('PROGRESS.ASM', 3861): 'prop', ('PROGRESS.ASM', 4394): 'ladder_bit',
    }
    _, instructions = code_of(asm)
    found = []
    for pc, (module, stmt) in instructions.items():
        if stmt.arg[0] != 'jauc' or stmt.arg[1][0].upper() != 'ANIM_CROWD':
            continue
        location = re.fullmatch(r'([^:]+):(\d+)>jsrp:4', str(stmt.loc))
        if not location:
            raise ValueError(f'Unhandled ANIM_CROWD entry at {stmt.loc}')
        source, line = location[1], int(location[2])
        name = sites.pop((source, line), None)
        continuation = pc + stmt.size
        if not name or continuation not in instructions or instructions[continuation][0] is not module:
            raise ValueError(f'Unhandled ANIM_CROWD continuation at {stmt.loc}')
        found.append((name, pc, continuation))
    if sites or len({address for _, _, address in found}) != len(found):
        raise ValueError(f'ANIM_CROWD call sites moved or alias each other: {sites}')
    return found


def crowd_animation_header(asm):
    commands = crowd_animation_commands(asm)
    operands = script_code_operands(asm, 'CANI_CODE')
    callbacks = {label.upper(): target for _, label, target in operands}
    if set(callbacks) != {'URN_SOUND', 'KILL_WATER', 'START_WATER', 'STOP_WATER', 'WATER_SOUND'} or any(
            target != callbacks[label.upper()] for _, label, target in operands):
        raise ValueError('CANI_CODE operands differ from the shipped C++ handlers')
    lines = ['// generated by tools/xlat/xgen.py - do not edit', '#pragma once', '#include <cstdint>', '',
             '#include "game/process_frame.h"', '', 'namespace wwf::animation_abi {', 'enum class CrowdOpcode : unsigned {']
    names = ('go_to', 'random_wait', 'end', 'code', 'random_repeat', 'next_repeat')
    lines += [f'    {name} = {i},' for i, name in enumerate(names)]
    lines += ['};', 'inline constexpr uint32_t crowd_commands[] = {']
    lines += [f'    0x{target:08X}u, // {label}' for _, label, target in commands]
    lines += ['};', 'enum class CrowdCallback : uint32_t {']
    lines += [f'    {label.lower()} = 0x{target:08X}u,' for label, target in sorted(callbacks.items())]
    lines += ['};', 'struct CrowdReturn { game::CrowdExit exit; uint32_t address; };',
              'inline constexpr CrowdReturn crowd_returns[] = {']
    lines += [f'    {{game::CrowdExit::{name}, 0x{address:08X}u}},'
              for name, _, address in crowd_continuations(asm)]
    lines += ['};', '} // namespace wwf::animation_abi', '']
    return '\n'.join(lines)


def error_log_header(asm):
    module = next(m for m in asm.modules if m.name == 'attract')
    entry = module.label_value('ERRORLOG')
    _, instructions = code_of(asm)
    registers = ('sp', 'a2', 'a3', 'a4', 'a5', 'a6', 'a7')
    pc = entry
    for expected in (('mmtm', registers), ('mmfm', registers), ('rets', ())):
        owner, statement = instructions[pc]
        opcode, args = statement.arg
        if owner is not module or (opcode, tuple(arg.strip().lower() for arg in args)) != expected:
            raise ValueError(f'release ERRORLOG has unexpected behavior at {pc:08X}')
        pc += statement.size
    return ('// generated by tools/xlat/xgen.py - do not edit\n#pragma once\n#include <cstdint>\n\n'
            f'namespace wwf::diagnostic_abi {{ inline constexpr uint32_t error_log = 0x{entry:08X}u; }}\n')


def particle_animation_header(asm):
    module = next(m for m in asm.modules if m.name == 'special')
    lines = ['// generated by tools/xlat/xgen.py - do not edit', '#pragma once',
             '#include <cstdint>', '#include <string_view>', '', 'namespace wwf::animation_abi {',
             'struct ParticleSymbol { std::string_view label; uint32_t address; };',
             'inline constexpr ParticleSymbol particle_commands[] = {']
    lines.extend(f'    {{"{label}", 0x{target:08X}u}},' for label, target in particle_animation_commands(asm))
    lines.extend(['};', 'inline constexpr ParticleSymbol particle_callbacks[] = {'])
    callbacks = sorted({(label, target) for _, label, target in particle_code_operands(asm)})
    lines.extend(f'    {{"{label}", 0x{target:08X}u}},' for label, target in callbacks)
    lines.append('};')
    for label in ('batU_anim', 'boneL_anim'):
        lines.append(f'inline constexpr uint32_t {label} = 0x{module.label_value(label):08X}u;')
    lines.extend(['constexpr uint32_t particle_callback_address(std::string_view label)', '{',
                  '    for (const auto &callback : particle_callbacks)',
                  '        if (callback.label == label) return callback.address;',
                  '    throw "unbound ASP_CODE callback";', '}', '} // namespace wwf::animation_abi', ''])
    return '\n'.join(lines)


def fighter_animation_header(asm):
    lines = ['// generated by tools/xlat/xgen.py - do not edit', '#pragma once',
             '#include <cstdint>', '#include <string_view>', '', 'namespace wwf::animation_abi {',
             'struct Command { std::string_view label; uint32_t address; };',
             'inline constexpr Command fighter_commands[] = {']
    lines.extend(f'    {{"{label}", 0x{target:08X}u}},' for label, target in fighter_animation_commands(asm))
    lines.extend(['};', '} // namespace wwf::animation_abi', ''])
    return '\n'.join(lines)


def target(mod, st, pc):
    """The address a jump, DSJ or call goes to (None for indirect ones)."""
    m, ops = st.arg
    if re.match(r'^(j[ar]\w+|callr|calla)$', m) and m != 'jump' and ops:
        text = ops[0]
    elif m.startswith('dsj') and len(ops) > 1:
        text = ops[1]
    else:
        return None
    text = re.sub(r'\.[SsLl]$', '', text.strip())
    return mod.eval_expr(text, st.idx, pc)


def padding_aliases(asm, at):
    """Labels in alignment padding: {label address: the instruction after the padding}. A dispatch to the label lands
    on that instruction (the padding is not run); a jump to it goes there."""
    alias = {}
    for mod in asm.modules:
        pending = []
        for st in mod.stmts:
            if st.kind == 'label':
                pending.append(st)
            elif st.kind == 'align':
                continue
            else:
                if st.kind == 'insn':
                    a = mod.pc_of(st)
                    for lab in pending:
                        la = mod.label_value(lab.arg)
                        if la != a and la not in at:
                            alias[la] = a
                pending = []
    return alias


def entries(asm, by_mod, at, alias):
    ent = set(alias.values())
    for mod, ins in by_mod.items():
        for name, st in mod.labels.items():
            a = mod.label_value(name)
            if a in at:
                ent.add(a)
        for k, (a, st) in enumerate(ins):
            m = st.arg[0]
            if TRANSFER.match(m) and k + 1 < len(ins):
                ent.add(ins[k + 1][0])
            t = target(mod, st, a)
            t = alias.get(t, t)
            if t is not None and t in at:
                ent.add(t)
            if any(re.search(r'\$(?!\w)', o) for o in st.arg[1]):
                ent.add(a)  # "$": the instruction's own address is named
    # code addresses in data (.long tables of routines, process wake addresses)
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind == 'data' and st.arg[0] == '.long':
                for (o, width, v), text in zip(xasm.data_bytes(mod, st), st.arg[1]):
                    # only values made of an address (a label): a number that happens to fall on code (an XY
                    # constant such as [-120,0] = FF880000h) is no entry - it split blocks wherever the layout put
                    # code there
                    if not mod.relocatable(text.strip(), st.idx):
                        continue
                    v = alias.get(v, v)
                    if v in at:
                        ent.add(v)
    return ent


def blocks(by_mod, ent):
    """{entry: instruction count} up to the next entry."""
    out = {}
    for mod, ins in by_mod.items():
        cur, n = None, 0
        for a, st in ins:
            if a in ent:
                if cur is not None:
                    out[cur] = n
                cur, n = a, 0
            n += 1
        if cur is not None:
            out[cur] = n
    return out


def check_entries(ref_dir, blk, at):
    ref = {}
    for f in os.listdir(ref_dir):
        if f.startswith('gsp_') and f.endswith('.c'):
            for m in re.finditer(r'case 0x([0-9A-F]+)u: L_[0-9A-F]+: (?:GSP_NATIVE(?:_TIMED)?\(c, 0x[0-9A-F]+u(?:, \d+)?\); )?'
                                 r'GSP_ENTER\(c, 0x[0-9A-F]+u, (\d+)\);', open(os.path.join(ref_dir, f)).read()):
                ref[int(m.group(1), 16)] = int(m.group(2))
    only_ours = sorted(set(blk) - set(ref))
    only_ref = sorted(set(ref) - set(blk))
    diff_n = sorted(a for a in set(blk) & set(ref) if blk[a] != ref[a])
    print(f'entries: ours {len(blk)}, reference {len(ref)}; only ours {len(only_ours)}, only reference '
          f'{len(only_ref)}, different block length {len(diff_n)}')
    for title, lst in (('only ours', only_ours), ('only reference', only_ref)):
        for a in lst[:12]:
            mod, st = at.get(a, (None, None))
            print(f'  {title}: {a:08X} {mod.name if mod else "?"} {st.loc if st else ""} '
                  f'{(st.arg[0] + " " + ",".join(st.arg[1])) if st else ""}')
    return not (only_ours or only_ref or diff_n)


def wake_symbols(asm):
    """Name the return from PRCSLP by its preceding assembly label; number multiple sleeps under one label."""
    for mod in asm.modules:
        sites = collections.defaultdict(list)
        label = None
        loop_target = None
        for st in mod.stmts:
            if st.kind == 'label':
                label = st.arg
            elif st.kind == 'insn':
                op, args = st.arg
                if label and op == 'calla' and args[0].upper() == 'PRCSLP':
                    sites[label].append(mod.pc_of(st) + st.size)
                # SLOOP loads the loop label into A7 and jumps to PRCLSP.
                if loop_target in mod.labels and op == 'jauc' and args[0].upper() == 'PRCLSP':
                    name = loop_target.replace('#', '.')
                    yield mod.label_value(loop_target), f'{mod.name.upper()}::{name}.wake', mod.name
                loop_target = args[0] if op == 'movi' and args[1].lower() == 'a7' else None
        for label, addresses in sites.items():
            for index, address in enumerate(addresses, 1):
                suffix = '' if len(addresses) == 1 else str(index)
                yield address, f'{mod.name.upper()}::{label.replace("#", ".")}.wake{suffix}', mod.name


def drone_script_sites(asm, macro):
    """The first instruction after DS_CODE or the script word after DS_CODEEND."""
    suffix = {'ds_code': 'code', 'ds_codeend': 'resume'}[macro]
    for mod in asm.modules:
        if mod.name.upper() != 'DRONE':
            continue
        sites = collections.defaultdict(list)
        label = None
        for st in mod.stmts:
            if st.kind == 'label':
                label = st.arg
            elif str(st.loc).lower().endswith(f'>{macro}:1'):
                sites[label].append(mod.pc_of(st) + st.size)
        for label, addresses in sites.items():
            name = f'DRONE::{label.replace("#", ".")}.{suffix}'
            for index, address in enumerate(addresses, 1):
                yield address, name + (str(index) if len(addresses) > 1 else ''), mod.name


def drone_script_header(asm, rom, kind):
    drone = next(module for module in asm.modules if module.name == 'drone')
    code = {address for address, _, _ in drone_script_sites(asm, 'ds_code')}
    resumes = {address for address, _, _ in drone_script_sites(asm, 'ds_codeend')}
    return xdrone.header(xdrone.steps(drone, rom, kind, code, resumes))


def drone_tables_header(asm, rom, kind):
    drone = next(module for module in asm.modules if module.name == 'drone')
    return xdrone.tables_header(drone, rom, kind)


def guest_call_returns(asm):
    """Guest return addresses observed by hardware waits and error logging, without installing native hooks."""
    targets = {
        'main': {'dirq': 'switch_stack'},
        'taker': {'__blk213#is_p1': 'adjust_view'},
        'ropes': {'__blk64#rope_common': 'a14', '__blk1#tightloop': 'a10',
                  '__blk1#no_flip': 'beginobj', '__blk1#no_flip2': 'beginobj'},
        'bakgnd': {'bgnd_addblk': 'getobj', '__blk26#trans': 'a14'},
        'crowd': {'__blk5#_code': 'a0'},
        'award': {'__blk325#lpa': 'anim_crowd', '__blk262#do_bar': 'beginobjp', '__blk262#do_text': 'beginobj',
                  '__blk262#do_icon_1': 'beginobj', '__blk262#do_icon_2': 'beginobj', '__blk262#do_icon_3': 'beginobj',
                  '__blk239#zip_exit': 'delobj', '__blk325#do_bonus': 'beginobj', '__blk325#dobicon_loop': 'beginobj',
                  '__blk325#del_bicon': 'delobj', '__blk325#dopicon_loop': 'beginobj', '__blk325#del_picon': 'delobj',
                  '__blk325#dufus_msg_box': 'beginobj', '__blk325#p1_dufus_box_pal': 'beginobjp',
                  '__blk325#dufus_done': 'delobj'},
        'lifebar': {'__blk365#maxok': 'beginobj', '__blk365#maxok2': 'beginobj',
                    'replace_wins': 'delobj', 'no_wins_1': 'delobj', 'no_wins_2': 'delobj',
                    '__blk355#cont': 'beginobj', '__blk355#freep': 'beginobj', '__blk233#flsh': 'anim_crowd', 'we_set_xpos': 'beginobj', 'we_have_numbers': 'beginobj',
                    'no_repos_this_num': 'beginobj', 'bar_set': 'beginobj', 'move_it_off': 'delobja8',
                    'no_a10_3': 'delobja8', 'do_combo_flash_again': 'anim_crowd', '__blk365#p1': 'beginobj', '__blk365#deldie': 'delobja8',
                    '__blk375#begin_obj': 'beginobjp', 'loop_rounds_on': 'wait_on_butn',
                    'loop_rounds_off': ('delobja8', 'delobj'), '__blk375#a3set': 'beginobjp',
                    '__blk375#skip_do_rounds': 'wait_on_butn', '__blk375#offscr_loop': 'kill',
                    'create_timeout': 'beginobj', 'create_disqual': 'beginobj', 'jump_out': 'delobja8',
                    'loop_timeout': 'anim_crowd', 'loop_disqual': 'anim_crowd',
                    'which_text_set': 'beginobj', 'which_bar_set': ('beginobj', 'zip_him_on'),
                    'on_left': 'beginobjp', 'on_left2': 'beginobj', 'on_left3': ('beginobj', 'zip_him_on'),
                    'in_forward_pos': 'beginobj', 'in_forward_pos2': ('beginobj', 'zip_him_on'),
                    'make_icon_glow': 'anim_crowd', 'icon_sparkle': ('beginobj', 'anim_crowd', 'delobja8'),
                    'create_perfect': 'beginobj', 'not_a_double': 'anim_crowd',
                    'create_double': ('beginobj', 'anim_crowd'), 'copy_obj_and_move_up2': 'beginobj',
                    'move_it_back': ('anim_crowd', 'delobja8'), 'normal_kill': 'delobja8',
                    'start_sparkle': ('beginobj', 'anim_crowd', 'delobja8'),
                    '__blk375#not_end': 'show_dufus_messages', 'no_lower': 'close_vert_screen_line',
                    'dont_update_clock': 'open_vert_screen_line'},
        'dnkseq3': {'__blk1046#no_flip': 'beginobj', '__blk1091#no_flip': 'beginobj'},
        'special': {'create_text_line': 'generic_display', '__blk318#loop': 'special_ani', '__blk318#loop0': 'special_ani'},
        'wrestle': {'mainlp': 'process_dispatch', 'start_match': 'special_wipeout',
                    'meter_pointers_set': 'open_progress_screen', 'game_loop': 'select_screen',
                    'not_finished_game': 'pregame_show', '__blk314#game': ('start_match', 'pin_speed_in_case'),
                    '__blk314#human_won': 'buyin_select', '__blk314#rr_cpuwon': 'buyin_select',
                    '__blk314#finished_rumble': ('show_most_damage', 'do_fireworks', 'game_beaten'),
                    'finished_game': ('do_fireworks', 'show_wrestler_end_story'),
                    '__blk314#no_stories': ('game_beaten', 'create_text_line')},
        'wrestle2': {'__blk224#begin_obj': 'beginobj', 'update_timer': 'change_image', '__blk446#ok2': 'change_image',
                     '__blk459#no_adj': 'beginobjp', '__blk459#wc_loop': 'change_image', '__blk459#wc_exit': 'delobja8'},
        'display': {'beginobj_tbl': 'beginobj', 'beginobjw_tbl': 'beginobjw'},
        'util': {'special_wipeout': 'wipeout2', 'wipeout': 'dirq_wait', 'wipeout2': 'dirq_wait'},
        'stories': {'show_wrestler_end_story': 'wipeout', '#mug_done': 'print_story'},
        'select': {'do_game_over': ('wipeout', 'generic_display'), 'select_screen': 'wipeout', 'pin_speed_in_case': 'wipeout', 'pregame_show': 'ask_belt_question',
                   '__blk361#type_set': 'close_progress_screen', '__blk361#oneplyrgm': 'ask_belt_question',
                   '__blk361#belt_is_set': ('close_screen_line', 'special_wipeout'), 'game_beaten': 'wipeout',
                   'which_playr_set': 'do_beaten_game', 'no_need_for_inputb': 'wipeout',
                   'no_problem2': 'print_inter', 'display_right_table': 'print_beaten',
                   '__blk199#time_ok': 'do_tag_game', 'no_need_for_inputc': ('wipeout', 'print_tag')},
        'dcssound': {'qsndrst_proc': 'qsndrst'},
        'attract': {'attract_mode': 'wipeout', 'creditscreen': 'crd_scrn2',
                    'octopus_page': ('special_wipeout', 'generic_display'), '__blk312#octo_init': '__blk312#wait_but',
                    '#no_bleedin_announcer': ('show_hstd', 'dcs_logo', 'show_sports_logo', 'show_gameplay',
                                              'creditscreen', 'show_title', 'do_hints', 'show_gen_tips',
                                              'show_bios', 'show_bios_tips', 'show_operatormsg',
                                              'show_time_date', 'show_copyright', 'aama_message'),
                    'aama_message': ('wipeout', 'do_the_grad_thang', 'wait_on_butn'),
                    '__blk39#bug': ('close_progress_screen', 'special_wipeout', 'wait_on_butn'),
                    'show_copyright': ('wipeout', 'wait_on_butn'),
                    'show_gen_tips': ('print_gen_tips', 'blow_0_to_1', 'wait_on_butn'),
                    'show_sports_logo': ('wipeout', 'wait_on_butn'), 'show_title': ('wipeout', 'wait_on_butn'),
                    'show_title2': ('wait_on_butn',),
                    'no_music': ('blow_0_to_1', 'wait_on_butn'),
                    'do_hints': ('close_screen_line', 'special_wipeout'),
                    'next_hint': ('open_screen_line', 'wait_on_butn'), 'dan_test': 'wipeout',
                    '__blk52#msg': 'dan_test',
                    '__blk52#nxt': ('wait_on_butn', 'scrn_scaleout', 'wipeout'),
                    'generic_display': 'wipeout', 'dcs_logo': 'wipeout', 'show_hstd': ('print_inter', 'blow_0_to_1'),
                    'just_wait_i': ('wait_on_butn', 'print_beaten', 'blow_0_to_1'),
                    'just_wait': ('wait_on_butn', 'print_tag', 'print_hscores', 'print_winstreaks', 'blow_0_to_1')},
        'audit': {'crd_scrn2': 'wipeout', 'kill_crd': 'wipeout'},
        'hstd': {'special_entry': 'a1', 'judder_shadow': 'anim_crowd'},
        'progress': {'flash_this_bit': 'anim_crowd', 'animate_obj': 'anim_crowd',
                     'put_up_progress': 'special_wipeout', 'no_it_is_not_8_on_1': 'open_screen_line'},
    }
    for mod in asm.modules:
        calls = targets.get(mod.name.lower())
        if not calls:
            continue
        label = None
        sites = collections.defaultdict(list)
        for st in mod.stmts:
            if st.kind == 'label':
                label = st.arg
            elif label and st.kind == 'insn':
                op, args = st.arg
                is_call = op in ('call', 'callr', 'calla') or (mod.name.lower() in ('special', 'award', 'attract', 'lifebar', 'taker', 'wrestle', 'stories', 'select', 'hstd', 'progress') and op == 'jauc')
                is_call = is_call or (mod.name.lower() == 'dcssound' and op == 'jauc')
                # HSTD SPECIAL_ENTRY: GETPC / ADDI / MOVE A7,-*A12 / JUMP A1, a JSRP to the entry screen
                is_call = is_call or (mod.name.lower() == 'hstd' and op == 'jump')
                if not is_call and not (mod.name.lower() == 'ropes' and op == 'exgpc'):
                    continue
                selected = calls.get(label.lower(), ())
                if isinstance(selected, str):
                    selected = (selected,)
                if args[0].lower() in selected:
                    name = f'{mod.name.upper()}::{label}.after_{args[0].lower()}'
                    sites[name].append(mod.pc_of(st) + st.size)
        for name, addresses in sites.items():
            for i, addr in enumerate(addresses, 1):
                yield addr, name + (f'.{i}' if len(addresses) > 1 else ''), mod.name


def natives(path, asm):
    """The entries native code may take over: labels or 0xADDR lines (# comments)."""
    names = {}
    entries = {name: (addr, name, mod) for addr, name, mod in (*wake_symbols(asm), *drone_script_sites(asm, 'ds_code'))}
    for addr, name, _ in entries.values():
        names[name] = {addr}
    for mod in asm.modules:
        for name in mod.labels:
            names.setdefault(name, set()).add(mod.label_value(name))
            # MODULE::label: that module only (a label used in several)
            names.setdefault(f'{mod.name.upper()}::{name}', set()).add(mod.label_value(name))
    # a named return of a guest call (MODULE::label.after_x): native code takes over where the call comes back
    for addr, name, _ in guest_call_returns(asm):
        names.setdefault(name, set()).add(addr)
    out, used_entries, bad = set(), [], []
    for raw in open(path, encoding='utf-8'):
        fields = raw.split()
        if not fields or fields[0].startswith('#'):
            continue
        t = fields[0]
        if len(fields) > 1 and not fields[1].startswith('#'):
            bad.append(raw.strip())
            continue
        if t.lower().startswith('0x'):
            out.add(int(t, 16))
            continue
        if t in names:  # a name used in several modules: every one of them (as the reference does)
            out |= names[t]
            if t in entries:
                used_entries.append(entries[t])
        else:
            bad.append(t)
    if bad:
        raise SystemExit(f'natives: unknown or ambiguous labels: {" ".join(bad[:20])}')
    return out, used_entries


# C inserted at a label: the diagnostics' ROM checksum is made to match (the program image is built from this source,
# not the L1.30 ROM the stored sums are for, so the self-test would report a ROM error).
def patches(asm):
    out = {}
    g = asm.globals.get('ROM_COMPARE')
    for mod in asm.modules:
        if 'ROM_COMPARE' in mod.labels:
            out[mod.label_value('ROM_COMPARE')] = 'c->r[8] = c->r[7];  /* patch: ROM_COMPARE */'
    return out


class Ctx:
    def __init__(self, mod, st, pc, next_pc, local, alias):
        self.mod, self.st, self.pc, self.next_pc, self.local_fn, self.alias = mod, st, pc, next_pc, local, alias
        t = target(mod, st, pc)
        self.target = None if t is None else alias.get(t, t) & 0xFFFFFFFF

    def value(self, text):
        return self.mod.eval_expr(re.sub(r'\.[SsLl]$', '', text.strip()), self.st.idx, self.pc) & 0xFFFFFFFF

    def local(self, addr):
        return self.local_fn(addr)


# The source's equates the rewritten game uses (src/game): structure fields, ids, flags - one namespace per file.
EQ_FILES = ('plyr.equ', 'mproc.equ', 'display.equ', 'game.equ', 'anim.equ', 'ring.equ', 'damage.equ', 'sound.equ',
            'sys.equ', 'special.equ', 'sound.h', 'gsp.equ', 'audit.equ', 'link.equ', 'hstd.asm', 'progress.asm', 'pal.asm', 'lifebar.asm', 'wrestle2.asm', 'bakgnd.asm', 'ropes.asm')


def equates_header(asm):
    """Each file's equates as the first module that includes it defines them."""
    by_file = collections.defaultdict(list)
    seen = set()
    for mod in asm.modules:
        for name, loc in mod.const_loc.items():
            f = loc.split(':')[0].lower()
            # GSP.EQU also contains assembler register aliases, which have no constant integer value.
            if f == 'link.equ' and name not in (
                    'HS_SIZE', 'INTER_TAB_ORIGIN', 'INTER_TAB_SELECT', 'BEATEN_TAB_ORIGIN', 'BEATEN_TAB_SELECT',
                    'TAG_TAB_ORIGIN', 'TAG_TAB_SELECT', 'PIN_SPEED_TAB_ORIGIN', 'PIN_SPEED_TAB_SELECT',
                    'STREAK_TABLE_ORIGIN', 'STREAK_TABLE_SELECT', 'C_BYTE_SIZE', 'C_WORD_SIZE', 'C_LONG_SIZE',
                    'ADJ_SIZE', 'ADJUSTORG', 'CREDITS', 'COIN_CKSUM_START', 'COIN_CKSUM_BYTES', 'COIN_CKSUM',
                    'COIN_SELECT', 'ADJUST_SELECT'):
                continue
            if f == 'ropes.asm' and name not in ('PD_OBJ2', 'PD_SCPTR', 'PD_SCCNT', 'PD_SQPTR', 'PD_SQCNT', 'PD_PRIORITY', 'PDBLKSIZ', 'PDBLKSTART'):
                continue
            if f == 'bakgnd.asm' and name not in ('MAP_X', 'MAP_W', 'MAP_H', 'MAP_HDR', 'MAP_CTRL', 'BLOCK_SIZE', 'MAP_Y', 'DISP_PAD', 'WIDEST_BLOCK'):
                continue
            if f == 'wrestle2.asm' and name not in ('GETUP_SIZE', 'ONSCR_X', 'OFFSCR_X', 'IPTR_FRAME', 'IPTR_GREEN', 'DISPLAY_VAL'):
                continue
            if f == 'lifebar.asm' and name not in ('LIFE_MAX', 'PLT_LIFE', 'PLT_SIZE', 'PLT_COMBO_SIZE', 'MD_LINK', 'MD_LIFE', 'MD_LBAK', 'MD_NAME', 'MD_COMBO', 'MD_SIZE', 'PLT_CLIFE', 'P1CNTR', 'P2CNTR', 'P1STATE', 'P2STATE'):
                continue
            if f == 'pal.asm' and name != 'FPALSZ':
                continue
            if f == 'progress.asm' and name not in ('P_WHICH_PAL', 'P_DMA_PAL_VAL', 'P_SIZE', 'NUM_PAL_BLOC', 'FINAL_BATTLE'):
                continue
            if f == 'hstd.asm' and name not in ('INTER_TAB_ENTRIES', 'BEATEN_TAB_ENTRIES'):
                continue
            if f == 'gsp.equ' and name not in ('HCOUNT', 'VCOUNT', 'INTENB', 'INTPEND', 'DIP', 'HEBLNK', 'DPYSTRT', 'DPYADR',
                                               'DPYCTL', 'PSIZE', 'CONTROL', 'NIL', 'DXV', 'SRT'):
                continue
            if (f, name) in seen or f not in EQ_FILES or not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*', name) or \
                    name.startswith('__'):
                continue
            seen.add((f, name))
            vals = {mod.const_value(name, at) if not isinstance(v, int) else v for at, v in mod.consts[name]}
            if len(vals) != 1:
                continue
            by_file[f].append((name, vals.pop() & 0xFFFFFFFF))
    lines = ['// generated by tools/xlat/xgen.py from the equates of the original source - do not edit', '#pragma once',
             '#include <cstdint>', '', 'namespace wwf::eq {']
    for f in EQ_FILES:
        ns = f.replace('.equ', '').replace('.', '_')  # sound.h: sound_h (sound.equ is sound)
        lines += ['', f'namespace {ns} {{  // {f.upper()}']
        lines += [f'constexpr uint32_t {n} = 0x{v:X}u;' for n, v in by_file[f]]
        lines += ['}']
    lines += ['', '}  // namespace wwf::eq', '']
    return '\n'.join(lines)


def write_if_changed(path, text):
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, 'w') as f:
            f.write(text)


def startup_cmos_costs(by_mod, at):
    """Original instruction counts for fixed-path CMOS calls made before the first display wait.

    The power-on video RAM test spans frames while interrupts are disabled. Earlier CMOS calls consume
    part of its first frame. Include every nested call and RETS in the original instruction budget.
    """
    names = {'HSTD': {'SET_PAGE', *(f'{operation}_{size}{suffix}' for operation in ('RC', 'WC')
                                    for size in ('BYTE', 'WORD', 'LONG') for suffix in ('', 'I'))},
             'AUDIT': {'DEF_PAGE'}}
    costs = {}

    def count(address, active):
        if address in costs:
            return costs[address]
        if address in active:
            raise ValueError(f'recursive startup CMOS call at {address:08X}')
        pc, total = address, 0
        while True:
            mod, st = at[pc]
            op = st.arg[0]
            total += 1
            if op == 'rets':
                break
            if op in ('callr', 'calla'):
                total += count(target(mod, st, pc), active | {address})
            elif TRANSFER.match(op):
                raise ValueError(f'startup CMOS timing requires a fixed path at {st.loc}: {op}')
            pc += st.size
        costs[address] = total
        return total

    for mod in by_mod:
        for label in names.get(mod.name.upper(), ()):
            count(mod.label_value(label), set())
    return costs


def generate(asm, out_dir, native_set, entry_names=()):
    import xsem
    by_mod, at = code_of(asm)
    boot_costs = startup_cmos_costs(by_mod, at)
    alias = padding_aliases(asm, at)
    ent = entries(asm, by_mod, at, alias)
    blk = blocks(by_mod, ent)
    patch = patches(asm)
    alias_by_target = collections.defaultdict(list)
    for la, ta in alias.items():
        alias_by_target[ta].append(la)
    names_at = collections.defaultdict(list)
    for mod in asm.modules:
        for name in mod.labels:
            if not name.startswith('__here'):
                names_at[mod.label_value(name)].append(name)
    os.makedirs(out_dir, exist_ok=True)
    table = []
    sources = []
    errors = 0
    pad_end = {}  # alignment padding: its start -> the address after it
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind == 'align' and st.size:
                a = mod.pc_of(st)
                pad_end[a] = a + st.size
    for mod, ins in by_mod.items():
        mine = {a for a, _ in ins}

        def local(addr, mine=mine):
            return f'L_{addr:08X}' if addr in mine and addr in ent else None
        name = mod.name.upper()
        lines = [f'/* {name}: generated by tools/xlat/xgen.py from the original source - do not edit */',
                 '#include "cpu/gsp.h"', '', f'void gsp_mod_{name}(gsp_t *c)', '{', '    switch (c->pc) {']
        for k, (a, st) in enumerate(ins):
            size = st.size
            nxt = a + size
            if a in ent:
                for la in alias_by_target.get(a, ()):
                    lines.append(f'    case 0x{la:08X}u:  /* {" ".join(names_at.get(la, []))} (before alignment) */')
                for nm in names_at.get(a, []):
                    lines.append(f'    /* {nm} */')
                nat = f'GSP_NATIVE(c, 0x{a:08X}u); ' if a in native_set else ''
                if a in native_set and a in boot_costs:
                    nat = f'GSP_NATIVE_TIMED(c, 0x{a:08X}u, {boot_costs[a]}); '
                label = f'    case 0x{a:08X}u: L_{a:08X}:'
                if name == 'ATTRACT' and 'ERRORLOG' in names_at.get(a, ()):
                    # Only the diagnostic benches compile this observation point.
                    lines.extend([label, '#ifdef WWF_BENCH_ERRORLOG', f'        GSP_NATIVE(c, 0x{a:08X}u);', '#endif'])
                    label = '       '
                lines.append(f'{label} {nat}GSP_ENTER(c, 0x{a:08X}u, {blk[a]});')
                if a in patch:
                    lines.append(f'        {patch[a]}')
            try:
                code, ends = xsem.emit(st.arg, Ctx(mod, st, a, nxt, local, alias))
            except Exception as e:  # noqa: BLE001
                errors += 1
                print(f'{st.loc}: {st.arg[0]} {",".join(st.arg[1])}: {e}')
                code, ends = f'gsp_unimplemented(c, 0x{a:08X}u, "{st.arg[0]}"); return;', True
            text = (st.arg[0] + ' ' + ','.join(st.arg[1])).replace('*/', '* /')
            lines.append(f'        GSP_TRACE_INSN(c, 0x{a:08X}u); {code}  /* {text} */')
            if not ends:
                following = ins[k + 1][0] if k + 1 < len(ins) else None
                if following != nxt:
                    after_pad = pad_end.get(nxt)
                    if nxt in alias:
                        lines.append(f'        goto L_{alias[nxt]:08X};  /* through alignment padding */')
                    elif after_pad is not None and after_pad == following and following in ent:
                        lines.append(f'        goto L_{following:08X};  /* through alignment padding */')
                    else:
                        lines.append(f'        c->pc = 0x{nxt:08X}u; return;')
        lines += ['    default:', '        c->fault = "no entry point"; c->fault_pc = c->pc; c->stop = 1; return;',
                  '    }', '}', '']
        path = os.path.join(out_dir, f'gsp_{name}.c')
        text = '\n'.join(lines)
        if not os.path.exists(path) or open(path).read() != text:
            with open(path, 'w') as f:
                f.write(text)
        sources.append(path)
        last_a, last_st = ins[-1]
        table.append((ins[0][0], last_a + last_st.size, name))
    lines = ['/* generated by tools/xlat/xgen.py - do not edit */', '#include "cpu/gsp.h"', '']
    lines += [f'void gsp_mod_{n}(gsp_t *c);' for _, _, n in table]
    lines += ['', 'const gsp_module gsp_modules[] = {']
    lines += [f'    {{0x{s:08X}u, 0x{e:08X}u, gsp_mod_{n}, "{n}"}},' for s, e, n in sorted(table)]
    lines += ['};', f'const int gsp_nmodules = {len(table)};', '']
    with open(os.path.join(out_dir, 'gsp_modules.c'), 'w') as f:
        f.write('\n'.join(lines))
    with open(os.path.join(out_dir, 'modules.cmake'), 'w') as f:
        f.write('set(WWF_XLAT_SOURCES\n' + ''.join(f'  ${{WWF_XLAT_DIR}}/gsp_{n}.c\n' for _, _, n in table)
                + '  ${WWF_XLAT_DIR}/gsp_modules.c\n)\n')
    # the program image and the symbols, for the engine's machine (machine/machine.cpp)
    rom, kind = xasm.image(asm)
    for name, data in (('rom.bin', bytes(rom)),):
        path = os.path.join(out_dir, name)
        if not os.path.exists(path) or open(path, 'rb').read() != data:
            with open(path, 'wb') as f:
                f.write(data)
    syms = xasm.symbols(asm)
    # a name more than one module defines also as MODULE::name (the engine looks a name up by its first address)
    count = collections.Counter(name for _, name, _ in syms)
    syms += [(a, f'{m.upper()}::{name}', m) for a, name, m in syms if count[name] > 1]
    syms.extend(entry_names)
    syms.extend(drone_script_sites(asm, 'ds_codeend'))
    syms.extend(guest_call_returns(asm))
    syms.sort()
    text = ''.join(f'{a:08X} {name}\n' for a, name, _ in syms)
    path = os.path.join(out_dir, 'symbols.txt')
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, 'w') as f:
            f.write(text)
    write_if_changed(os.path.join(out_dir, 'eq.h'), equates_header(asm))
    write_if_changed(os.path.join(out_dir, 'moves.inc'), xmoves.header(asm)[0])
    write_if_changed(os.path.join(out_dir, 'fighter_animation.inc'), fighter_animation_header(asm))
    write_if_changed(os.path.join(out_dir, 'particle_animation.inc'), particle_animation_header(asm))
    write_if_changed(os.path.join(out_dir, 'crowd_animation.inc'), crowd_animation_header(asm))
    write_if_changed(os.path.join(out_dir, 'drone_scripts.inc'), drone_script_header(asm, rom, kind))
    write_if_changed(os.path.join(out_dir, 'drone_tables.inc'), drone_tables_header(asm, rom, kind))
    write_if_changed(os.path.join(out_dir, 'error_log.inc'), error_log_header(asm))
    # every block (entry, instruction count): the engine checks native code's block charges against it
    # (WWF_BLK_CHECK, src/native/native.cpp)
    text = ''.join(f'{a:08X} {n}\n' for a, n in sorted(blk.items()))
    path = os.path.join(out_dir, 'blocks.txt')
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, 'w') as f:
            f.write(text)
    print(f'{len(table)} modules, {sum(len(i) for i in by_mod.values())} instructions, {len(ent)} entries, '
          f'{len(native_set & ent)} native entries, {errors} errors')
    return errors


def main(argv):
    extras = argv[argv.index('--extras') + 1] if '--extras' in argv else None
    gen = argv[argv.index('--gen') + 1] if '--gen' in argv else None
    orig = argv[argv.index('--orig') + 1] if '--orig' in argv else None
    asm = xasm.assemble(orig=orig, gen=gen, extras=extras)
    by_mod, at = code_of(asm)
    alias = padding_aliases(asm, at)
    ent = entries(asm, by_mod, at, alias)
    blk = blocks(by_mod, ent)
    if '--check-entries' in argv:
        return 0 if check_entries(argv[argv.index('--check-entries') + 1], blk, at) else 1
    nat, entry_names = natives(argv[argv.index('--natives') + 1], asm) if '--natives' in argv else (set(), [])
    nat |= xmoves.header(asm)[1]  # the wrestlers' moves read as data (src/game/strikes.cpp takes them over)
    out = argv[argv.index('--out') + 1] if '--out' in argv else os.path.join(ROOT, 'build', 'xlat', 'c')
    return 1 if generate(asm, out, nat, entry_names) else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
