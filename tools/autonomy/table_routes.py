"""Reviewed native consumers of original ROM tables with unnamed entry points."""
from collections import defaultdict
from dataclasses import dataclass
import hashlib
import re

from build_env import ROOT


@dataclass(frozen=True)
class Route:
    operands: tuple[str, ...]
    sources: tuple[str, ...]
    consumer: str
    evidence: str
    limit: int | None = None
    indexed: bool = True
    offsets: tuple[int, ...] | None = None
    start: int | None = None
    outside_player: bool = False


def names(prefix, words):
    return tuple(prefix + word for word in words.split())


PARTICLES = ('game/particle_animation.cpp',)
CROWD = ('game/crowd_tracks.cpp', 'game/progress_effects.cpp', 'machine/player_animation_legacy.cpp')
IO_MAP = ('game/attract_screens.cpp', 'machine/machine.cpp')
STANDALONE = 'machine/no_translated_modules.cpp'

ROUTES = {
    ('main', 'AddressTable'): Route(
        ('InitAddresses', 'AddressSet1', 'AddressSet2', 'AddressSet3', 'AddressSet4'),
        IO_MAP, 'Machine::set_io_map', 'all five board maps select explicit C++ port values'),
    ('main', '_SecurityFunctions'): Route(
        ('SetAddresses',), IO_MAP, 'rotate_board_ports / Machine::set_io_map',
        'the attract remap invokes the only delivered security service directly; diagnostic fallbacks stay in the AST'),
    ('main', 'ALARM_TAB'): Route(
        ('RemapIO',) * 4, ('game/dirq.cpp', 'game/attract_screens.cpp', STANDALONE),
        'clock_update / after_credits3',
        'the standalone link skips the cabinet alarm and date screen even with a saved clock phase or enabled DIP. '
        'The translated reference retains the cabinet clock.',
        offsets=(64, 160, 256, 352), outside_player=True),
    ('main', 'giiend'): Route(
        names('badtrap', '31 30 29 28 27 26 25 24 23 22 21 20 19 18 17 16 15 14 13 12 11') + ('DIRQ',) +
        names('badtrap', '9 8 7 6 5 4') + ('trap3_handler', 'wrom_int', 'dma_irq', 'init_prog'),
        ('machine/machine.cpp', 'machine/cpu.cpp', 'game/display.cpp', 'game/dirq.cpp', 'game/lockup.cpp',
         'game/attract_screens.cpp', STANDALONE),
        'Machine::bind_trap_vectors / gsp_trap_target',
        'the standalone reset and interrupt paths resolve destinations from the C++ map. '
        'The DIRQ bench compares all 32 targets and their trap frames with the original, then removes the ROM vectors.',
        start=0xfffffc00),
    ('bakgnd', 'z_t'): Route(
        ('bak_null',) * 6 + ('DO_FLASH', 'DO_JASON_CROWD', 'DO_TONY_CROWD', 'DO_VOGEL_CROWD') + ('bak_null',) * 32,
        ('game/background.cpp', 'game/crowd_animation.cpp', 'machine/player_arena_effects.cpp'),
        'add_background_block / attach_background_actor',
        'Z 80..99 selects the null action, a direct crowd flash task or one of three actors', limit=20),
    ('wrestle', '__blk591#walk_table'): Route(
        names('__blk591#', 'zip up down zip left up_left down_left zip right up_right down_right zip zip zip zip zip'),
        ('game/walk.cpp',), 'apply_walking / walks',
        'the standalone direction switch handles eight movement masks and uses the stance for the other masks'),
    ('wrestle', 'switch_t'): Route(
        ('LCOIN', 'RCOIN', 'plyr_strtb1', 'SLAM_SW', 'DIAG', 'plyr_strtb2', 'SERVICE',
         'CCOIN', 'XCOIN', 'VOLBTN_PRESS', 'VOLBTN_PRESS', 'DBV'),
        ('game/cabinet_input.cpp',), 'drain_switch_events / bind_switch_events',
        'the C++ switch map covers each populated record and the switch queue bench checks all 32 event numbers. '
        'Cabinet-only tasks are still scheduled at their compatibility entry',
        offsets=tuple(number * 48 + 16 for number in (16, 17, 18, 19, 20, 21, 22, 23, 24, 27, 28, 31))),
    ('special', '__blk574#ani_commands'): Route(
        names('_asp_', 'zip end die repeat goto collbox zerovels add_yvel setword setlong code waitnegyvel '
                       'zeroyvel waithitgnd set_grav'), PARTICLES, 'decode_particle_tick',
        'all fifteen command ordinals are checked against the assembled table; the standalone build uses generated '
        'command identities and keeps the ROM table reader in the translated reference'),
    ('dcssound', 'tune_commands'): Route(
        names('tc_', 'send setpri endtune sleep send2'), ('game/sound_tick.cpp', 'machine/player_tune_legacy.cpp'), 'run_tune',
        'the five tune opcodes select C++ handlers with the original entries erased in the sound tick bench. '
        'The standalone bench reloads a pending tune and stops invalid opcodes instead of dispatching to a guest address.'),
    ('crowd', '__blk5#cani_commands'): Route(
        names('__blk5#_', 'goto rndwait END_ANIM CODE RANDOM_REPEAT SHOULD_WE_WE_REPEAT'),
        CROWD, 'advance_crowd_track',
        'all six ordinals and five CANI_CODE operands are checked against assembled data; the standalone decoder '
        'works with the table erased and rejects unsupported commands and callbacks without guest dispatch'),
}
for label, operands in {
    'bat_anim': ('__blk703#bat_bounce', '__blk703#choose_anim'),
    'batLR_anim': ('__blk703#fliponx', '__blk703#set_yvel'),
    'batU_anim': ('__blk703#set_yvel',),
    'bone2_anim': ('__blk727#choose_anim',),
    'salt_grow': ('__blk787#set_xv',),
    'reaper_grow': ('__blk787#set_xv',),
    'saltsplat_anim': ('__blk787#adjust_vels', '__blk787#adjust_vels'),
}.items():
    ROUTES['special', label] = Route(
        operands, PARTICLES, 'run_script_callback',
        'ASP_CODE selects the directly invoked callback by the original operand', indexed=False)

# Freeze the reviewed consumers, including symbol literals. Any source change
# reopens its proof until checked. The slot sequence is re-read from the linked
# assembly each time, and legacy fallbacks remain visible in the C++ AST.
REVIEWED_SOURCES = {
    'game/attract_screens.cpp': 'd1af9ad5e78fefe453161b0ecca73180e87a29bb0002069d0452205353a59ecc',
    'game/dirq.cpp': 'da83bd243045b24a58d8190a172d0fd8faf4adf84e6214a0d9863fd8f90fb30c',
    'game/display.cpp': '3cb7d64bf314b3119ec3fb649845333eac1f9e249004178015cbfdcd3f37166f',
    'game/lockup.cpp': 'b3b671e3c3302ea950ab5ec28d61ce9bb24b4a6526900c983f3a78b19e7388f3',
    'machine/machine.cpp': '89a14b0abfcd0ffa7a767d3d9dfbb30987793a78ad8bd4662bc87292280417f8',
    'machine/cpu.cpp': '39ba9d39ac1e5b62b4d1cfa022cf9d15d8c5ddb00c602f33c553079194fbd37b',
    STANDALONE: 'cbd101ef55c4cc15634630ec5cca3d28b976588fd7b6c1739e3f2da1537aecc7',
    'game/background.cpp': '4a0ca8cb8679efbdca51e299b03df35abf5658dc270d707141072a3361ba4810',
    'game/crowd_animation.cpp': 'acd5eacab40473f0eeec27b10c22b0633937283e23f12ed4d9628e1b3a78ecc0',
    'machine/player_arena_effects.cpp': '7fdcfc359468e563dec351707df63caa9f906293a91f4066efe02a61182f7093',
    'game/walk.cpp': 'e3475a0e2892c4ec92b7910c99101165bbcaab61d9cbbdfa99a7fe174cf4cab5',
    'game/cabinet_input.cpp': 'fe619aabc9027e4040cdee49bdb6255a44299f9514a2b43a509baec36fcf480d',
    'game/particle_animation.cpp': 'b3082a1070f6bded1aaf9818bf2fa5358b6af374e8278ef960d5cca271334c85',
    'machine/player_tune_legacy.cpp': '0ce436c0aaf8b6f760f4282139d9c28e6185115b4b80e71d3788adf0f9c6ecc0',
    'game/sound_tick.cpp': 'f292f9b6c2d8641c778c3d866b277e0e4f202e0fedffed9641c7715ec3f85016',
    'game/crowd_tracks.cpp': 'aa71ea4d91eed52b26fc0fcd9bf225d219c9e47f97b163db3099d2c376f6fef9',
    'game/progress_effects.cpp': '4f3f613a8fa60d5f28f909fba5deca534fcdaa864847939de5ec7a58b8420442',
    'machine/player_animation_legacy.cpp': 'fdca06a280f836673960ce899b10ec9cfa4ecf8adae5cf1d88632f8efa575539',
}


def tune_cursor_sources(asm):
    """List assembled absolute references and the named channel-offset writes."""
    sound = next(module for module in asm.modules if module.name == 'dcssound')
    names = [f'chan{index}scp' for index in range(1, 5)]
    cursors = [sound.label_value(name) for name in names]
    found = dict(reads=[], absolute_writes=[], offset_writes=[])
    for module in asm.modules:
        for stmt in module.stmts:
            if stmt.kind != 'insn' or stmt.arg[0] not in ('move', 'movb'):
                continue
            pc = module.pc_of(stmt)
            src, dst, *_ = stmt.arg[1]
            # MOVE selects a status-register field, so use its maximum span.
            bits = 8 if stmt.arg[0] == 'movb' else 32
            for operand, field in ((src, 'reads'), (dst, 'absolute_writes')):
                if not operand.startswith('@'):
                    continue
                addr = module.eval_expr(operand[1:], stmt.idx, pc) & 0xffffffff
                for name, cursor in zip(names, cursors):
                    if addr < cursor + 32 and cursor < addr + bits:
                        found[field].append(dict(module=module.name, pc=f'{pc:08X}', slot=name,
                                                 operand=operand, maximum_width=bits))
            if re.search(r'\(sndscp\)$', dst, re.IGNORECASE):
                found['offset_writes'].append(dict(module=module.name, pc=f'{pc:08X}', operand=dst))
    return found


def verify_variant_linkage(build, report, provider):
    player = f'player_{provider}.cpp.obj'
    reference = f'reference_{provider}.cpp.obj'
    game_objects = report['link']['map_objects']
    reference_map = (build / 'wwf_engine.map').read_text(encoding='utf8')
    if player not in game_objects or reference in game_objects or reference not in reference_map or player in reference_map:
        raise ValueError(f'{provider} provider linked into the wrong executable')


def verify_fighter_animation_commands(asm, build):
    from xgen import fighter_animation_commands, fighter_animation_header

    generated = build / 'xlat/fighter_animation.inc'
    if generated.read_text(encoding='utf8') != fighter_animation_header(asm):
        raise ValueError('linked fighter animation command metadata differs from the original table')
    commands = fighter_animation_commands(asm)
    return dict(count=len(commands), status='confirmed',
                source='ANIM::__blk185#ani_commands',
                evidence='assembled slots match the generated command identities; only the reference links guest dispatch',
                slots=[dict(opcode=index, label=label, address=f'{address:08X}')
                       for index, (label, address) in enumerate(commands)])


def verify_particle_animation_commands(asm, build):
    from xgen import particle_animation_commands, particle_animation_header, particle_code_operands

    generated = build / 'xlat/particle_animation.inc'
    if generated.read_text(encoding='utf8') != particle_animation_header(asm):
        raise ValueError('linked particle script metadata differs from the assembled source')
    commands = particle_animation_commands(asm)
    operands = particle_code_operands(asm)
    return dict(count=len(commands), status='confirmed', source='SPECIAL::__blk574#ani_commands',
                evidence='assembled command slots and ASP_CODE operands match the generated decoder identities; '
                         'the reference and player use separate animation compatibility sources',
                slots=[dict(opcode=index, label=label, address=f'{address:08X}')
                       for index, (label, address) in enumerate(commands)],
                callback_targets=len({target for _, _, target in operands}),
                callback_operands=[dict(site=f'{site:08X}', label=label, address=f'{target:08X}')
                                   for site, label, target in operands])


def verify_crowd_animation_commands(asm, build):
    from xgen import crowd_animation_commands, crowd_animation_header, crowd_continuations, script_code_operands

    generated = build / 'xlat/crowd_animation.inc'
    if generated.read_text(encoding='utf8') != crowd_animation_header(asm):
        raise ValueError('linked crowd script metadata differs from the assembled source')
    commands = crowd_animation_commands(asm)
    operands = script_code_operands(asm, 'CANI_CODE')
    returns = crowd_continuations(asm)
    return dict(count=len(commands), status='confirmed', source='CROWD::__blk5#cani_commands',
                evidence='assembled slots and CANI_CODE operands match generated identities; the same verified '
                         'standalone animation provider handles crowd, particle and fighter commands',
                slots=[dict(opcode=index, word=word, label=label, address=f'{address:08X}')
                       for index, (word, label, address) in enumerate(commands)],
                callback_operands=[dict(site=f'{site:08X}', label=label, address=f'{target:08X}')
                                   for site, label, target in operands],
                continuations=[dict(site=f'{site:08X}', completion=name, address=f'{address:08X}')
                               for name, site, address in returns])


def verify_release_error_log(asm, build, report):
    from xgen import error_log_header

    verify_variant_linkage(build, report, 'error_log')
    if (build / 'xlat/error_log.inc').read_text(encoding='utf8') != error_log_header(asm):
        raise ValueError('linked ERRORLOG metadata differs from the assembled release routine')


def verified_sources(report):
    if report['link']['missing_compile_commands'] or not all(unit['ast_ok'] for unit in report['units']):
        return set()
    result = set()
    for name, checksum in REVIEWED_SOURCES.items():
        if name == STANDALONE and (report['link_checks']['game_modules'] or report['link_checks']['game_archive']):
            continue
        location = 'engine/src/' + name
        if location in report['linked_project_files'] and location.rsplit('/', 1)[1]+'.obj' in report['link']['map_objects']:
            content = (ROOT/location).read_text(encoding='utf8')
            if hashlib.sha256(content.encode()).hexdigest() == checksum:
                result.add(name)
    return result


def prove_slots(slots, sources, starts, routes=ROUTES):
    tables = defaultdict(list)
    for slot in slots:
        tables[slot['module'],slot['owner_label']].append(slot)
    proofs = {}
    for key, route in routes.items():
        rows = tables[key]
        if not set(route.sources) <= sources:
            continue
        if tuple(row['operand'] for row in rows) != route.operands or any(
                row['kind'] != 'code_pointer' or not row['target'] for row in rows):
            continue
        if route.indexed:
            start = route.start if route.start is not None else starts.get(key)
            offsets = route.offsets if route.offsets is not None else tuple(32 * index for index in range(len(rows)))
            if start is None or len(offsets) != len(rows) or any(
                    int(row['site'], 16) != start + offset for row, offset in zip(rows, offsets)):
                continue
        for index, slot in enumerate(rows):
            if slot['entry_status'] != 'inspect_caller':
                continue
            if route.outside_player:
                status, evidence = 'excluded', route.evidence
            elif route.limit is not None and index >= route.limit:
                status = 'excluded'
                evidence = f'both table consumers guard the lookup to its first {route.limit} entries'
            else:
                status, evidence = 'possible', route.evidence
            proofs[slot['site']] = dict(**slot, status=status, evidence=evidence, cpp_consumer=route.consumer,
                                       source_files=['engine/src/'+name for name in route.sources], ordinal=index)
    return proofs


def prove_disabled_security_table(asm, slots, transfers):
    main = next(module for module in asm.modules if module.name == 'main')
    table = 'SecFuncTable'
    if not {'SecFuncCheck', 'InitPIC', table} <= main.labels.keys():
        return {}
    if any(table in module.defs for module in asm.modules):
        return {}
    entry = main.label_value('SecFuncCheck')
    end = main.label_value('InitPIC')
    code = [st for st in main.stmts if st.kind == 'insn' and entry <= main.pc_of(st) < end]
    if not code or main.pc_of(code[0]) != entry or code[0].arg[0] != 'rets':
        return {}
    if any(entry < main.label_value(name) < end for name in main.defs & main.labels.keys()):
        return {}
    name = re.compile(r'\bSecFuncTable\b', re.I)
    readers = [(module, st) for module in asm.modules for st in module.stmts
               if st.kind in ('insn', 'data') and any(name.search(operand) for operand in st.arg[1])]
    if len(readers) != 1 or readers[0][0] is not main or readers[0][1] not in code[1:]:
        return {}
    if any(name.search(str(expr)) for module in asm.modules for defs in module.consts.values() for _, expr in defs):
        return {}
    for row in (*slots, *transfers):
        if row['target'] and entry < int(row['target'], 16) < end:
            if not entry < int(row['site'], 16) < end:
                return {}
    return {row['site']: dict(**row, status='excluded',
                              evidence=f'SecFuncCheck returns at {entry:08X}. Its sole table read at '
                                       f'{main.pc_of(readers[0][1]):08X} has no linked alternate entry.',
                              cpp_consumer='', source_files=['third_party/orig/MAIN.ASM'])
            for row in slots if row['module'] == 'main' and row['owner_label'] == table
            and row['operand'] == 'RemapIO' and row['entry_status'] == 'inspect_caller'}
