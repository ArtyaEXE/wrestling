"""Reviewed storage flows whose callback values come from the typed AST."""
from collections import defaultdict
from dataclasses import dataclass
import hashlib
import re

from build_env import ROOT


@dataclass(frozen=True)
class Flow:
    scope: tuple[str, ...]
    tokens: str
    signature: str
    explanation: str
    consumers: tuple[tuple[str, str, str, str], ...]


GAME = 'engine/src/game/'
CPU = 'engine/src/machine/cpu.cpp'
GSP = 'engine/src/machine/cpu/gsp.h'
MACHINE = 'engine/src/machine/machine.cpp'
CORE = 'engine/src/core_machine.cpp'

# The signatures cover the reviewed occurrences of the named storage, setters
# and aliases. They ignore line numbers, spaces and comments. Callback values
# are obtained anew from the compiler, including the generated move table.
FLOWS = (
    Flow((GAME+'anim.cpp',), r'\b(?:AnimationCallback|callbacks|callback|scripts)\b',
         '13650c3bce5c258b78e4',
         'the animation lookup reads callbacks; its only writer copies the invoke and spawn fields of scripts',
         (('animation-callbacks', GAME+'anim.cpp', 'ani_code', 'invoke'),
          ('animation-particle', GAME+'anim.cpp', 'ani_code', 'spawn'))),
    Flow((GAME+'anim.cpp',), r'\b(?:CommandEntry|command_table|kCommands|fill_commands|entry|CMD_AS|CMD_NAMED)\b',
         '8433a0538f7ce00e4adc',
         'fill_commands checks uniqueness and only copies the 131 rows of kCommands; read_script bounds the index',
         (('animation-direct', GAME+'anim.cpp', 'read_script', 'direct'),)),
    Flow((GAME+'drone.cpp',), r'\b(?:ScriptCode|script_code|bindings|site)\b', '93fecaaeb0044bf70f6f',
         'the private job table is initialized by copying bindings; the executor reads it by const reference',
         (('drone-script', GAME+'drone.cpp', 'execute_script_code', 'handler'),)),
    Flow((GAME+'match_sounds.cpp',), r'\b(?:SoundAction|actions|action|match_sound_action)\b', 'c230770e2a265a66185c',
         'match_sound_action reads the actions table; initialization only changes its address keys',
         (('match-sound', GAME+'match_sounds.cpp', 'run_animation_sound', 'match'),
          ('match-sound', GAME+'match_sounds.cpp', 'lambda', 'play'))),
    Flow((GAME+'match_sounds.cpp',), r'\b(?:AnimationSoundAction|animation_sounds|effect)\b', '614f290ae80378c94277',
         'run_animation_sound reads the animation sound table; initialization only changes its address keys',
         (('animation-sound', GAME+'match_sounds.cpp', 'run_animation_sound', 'play'),)),
    Flow((GAME+'moves.cpp',), r'\b(?:W|ws|Handler|handlers|register_w|move_w)\b', '71c8acf036504b680718',
         'register_w initializes W::handlers and the match reads the handlers through const W references',
         (('fighter-mode', GAME+'moves.cpp', 'move_w', 'fn'),)),
    Flow((), r'\b(?:callers|bind_screen_wipe|WipeCaller)\b', '563752fa08ff815f8f49',
         'bind_screen_wipe is the only callback writer; the typed caller or a validated saved return selects the row',
         (('wipe-return', GAME+'screen_wipe.cpp', 'resume_screen_wipe', 'fn'),)),
    Flow((GAME+'strikes.cpp',), r'\b(?:Prog|progs|kProgs|run_prog|shared_action|flow)\b', '856f9dda5c29b053575c',
         'the address map stores const pointers to rows of the linked generated kProgs table',
         (('generated-move', GAME+'strikes.cpp', 'run_prog', 'shared_action'),
          ('generated-move-flow', GAME+'strikes.cpp', 'run_prog', 'flow'))),
    Flow((), r'\b(?:gsp_block_profile|block_profile)\b|(?:->|\.)\s*(?:observe|started)\b', '3b66b7c203f9e446e4cd',
         'the core supplies the initialized block profile; reset preserves it and game guards only read it',
         (('profile-observe', GSP, 'gsp_profile_block', 'observe'),
          ('profile-started', GAME+'reactions.cpp', 'hit_stuff', 'started'),
          ('profile-started', CPU, 'dispatch', 'started'))),
    Flow((), r'\b(?:gsp_call_profile|call_profile)\b', '666cd8c3d3fadc6db2f6',
         'the core initializes the profiling record callback; CPU reset preserves the profile pointer',
         (('profile-record', CPU, 'gsp_call', 'record'),)),
    Flow((), r'(?:->|\.)\s*(?:trace|intro_trace|prev_user|prev)\b|\(\s*\*\s*(?:trace|prev)\s*\)',
         '6ce62c2899bc8ca1f089',
         'the machine and core install the trace functions; clearing, resets and game guards add no pointer values',
         (('cpu-trace', CPU, 'gsp_run', 'trace'),
          ('cpu-trace', CORE, 'lambda', 'prev'))),
    Flow((), r'\b(?:dma_draw|sound_byte|sound_event|vram_read)\b', 'e6feb51cebde0ce8bcf6',
         'machine callbacks default to null and their only non-null assignments are in core initialization',
         (('dma_draw', MACHINE, 'write16', 'dma_draw'),
          ('dma_draw', MACHINE, 'submit_draw', 'dma_draw'),
          ('sound_byte', MACHINE, 'write16', 'sound_byte'),
          ('sound_byte', MACHINE, 'reset_sound_line', 'sound_byte'),
          ('sound_event', MACHINE, 'reset_sound_line', 'sound_event'),
          ('sound_event', MACHINE, 'try_send_boot_pulse', 'sound_event'),
          ('sound_event', MACHINE, 'try_send_sound_command', 'sound_event'),
          ('vram_read', MACHINE, 'gsp_read', 'vram_read'))),
    Flow((), r'\b(?:input_fn|InputWordFn|set_input_words)\b', '40ea565899574ce529b4',
         'set_input_words installs the only value in the board input slot',
         (('board-input', 'engine/src/native/native.cpp', 'in_word', 'input_fn'),)),
)


# String and raw string literals are not scanned for identifiers. Retaining a
# placeholder preserves the positions of adjacent code on a line.
COMMENTS_AND_STRINGS = re.compile(
    r'R"([^ ()\\\t\r\n]{0,16})\(.*?\)\1"|//[^\r\n]*|/\*.*?\*/|'
    r'"(?:[^"\\\r\n]|\\.)*"|\'(?:[^\'\\\r\n]|\\.)*\'', re.S)
TOKENS = re.compile(r'[A-Za-z_][A-Za-z_0-9]*|[0-9][A-Za-z_0-9\']*|'
                    r'->\*|<<=|>>=|\.\.\.|<=>|::|->|\+\+|--|<<|>>|&&|\|\||'
                    r'[+*/%<>=!&|^-]=|##|[^\s]')


def code_lines(text):
    def blank(match):
        literal = match[0].startswith(('"', "'", 'R"'))
        gaps = '\n' * match[0].count('\n')
        return (' "" ' if literal else ' ') + gaps
    return COMMENTS_AND_STRINGS.sub(blank, text).splitlines()


def flow_signature(flow, files):
    names = (path for path in files if not flow.scope or path in flow.scope)
    pattern = re.compile(flow.tokens)
    references = [(path, ' '.join(TOKENS.findall(line))) for path in sorted(names)
                  for line in files[path] if pattern.search(line)]
    if not references:
        return '', []
    data = '\n'.join(f'{path}:{line}' for path, line in references).encode('utf8')
    return hashlib.sha256(data).hexdigest()[:20], references


def bind_storage_flows(report):
    files = {path: code_lines((ROOT/path).read_text(encoding='utf8', errors='replace'))
             for path in report['linked_project_files']}
    prove_storage_flows(FLOWS, files, report)


def prove_storage_flows(flows, files, report):
    if report['link']['missing_compile_commands'] or not all(u['ast_ok'] for u in report['units']):
        return
    by_location = defaultdict(list)
    for site in report['sites']:
        if site['family'] in ('indirect-call', 'return-indirect-call') and site['status'] == 'unknown':
            path = site['location'].rsplit(':', 2)[0]
            by_location[path, site['owner'], site['operand']].append(site)
    raw = report['callback_sources']
    open_sources = report['open_callback_sources']
    bound = {}
    for flow in flows:
        signature, _ = flow_signature(flow, files)
        if signature != flow.signature:
            report['gaps'].append(dict(location=flow.consumers[0][1],
                                       reason=f'recheck changed callback storage flow {flow.consumers[0][0]}'))
            continue
        for group, path, owner, operand in flow.consumers:
            candidates = raw.get(group)
            if not candidates or group in open_sources:
                if by_location[path, owner, operand]:
                    report['gaps'].append(dict(location=path, reason=f'incomplete typed callback sources for {group}'))
                continue
            for site in by_location[path, owner, operand]:
                if group == 'match-sound' and '@F@match_sound_action#' not in site['callee_usr']:
                    continue
                site.update(status='possible', evidence=flow.explanation, storage_flow=group)
                bound[group] = sorted({target for _, target in candidates})
    report['storage_dispatch_targets'] = bound
