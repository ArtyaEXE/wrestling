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
         'a00805f50ff5502b4c59',
         'the animation lookup reads callbacks; its only writer copies scripts[].invoke',
         (('animation-callbacks', GAME+'anim.cpp', 'ani_code', 'invoke'),)),
    Flow((GAME+'anim.cpp',), r'\b(?:CommandEntry|command_table|kCommands|fill_commands|entry|CMD_AS)\b',
         'f5442685cc432f144bb8',
         'fill_commands only copies kCommands; each constructor initializes one callback field',
         (('animation-legacy', GAME+'anim.cpp', 'read_script', 'fn'),
          ('animation-direct', GAME+'anim.cpp', 'read_script', 'direct'))),
    Flow((GAME+'anim.cpp',), r'\b(?:part|measure)\b', '004a03be2e9d2d1f48b1',
         'the local part lambda stays in ani_superslave2 and all four calls supply the measure argument',
         (('measure-pose', GAME+'anim.cpp', 'lambda', 'measure'),)),
    Flow((), r'\b(?:draw_entry|DmaDrawFn|set_dma_draw)\b', '4cddad547e067859e470',
         'set_dma_draw installs the only value in the display callback slot',
         (('display-dma', GAME+'display.cpp', 'consume_dma', 'draw_entry'),)),
    Flow((GAME+'drone.cpp',), r'\b(?:ScriptCode|script_code|bindings|site)\b', '93fecaaeb0044bf70f6f',
         'the private job table is initialized by copying bindings; the executor reads it by const reference',
         (('drone-script', GAME+'drone.cpp', 'execute_script_code', 'handler'),)),
    Flow((GAME+'match_sounds.cpp',), r'\b(?:SoundAction|actions|action|match_sound_action)\b', 'ec0d79a93422300da50b',
         'match_sound_action reads the actions table; initialization only changes its address keys',
         (('match-sound', GAME+'anim.cpp', 'ani_code', 'sound'),
          ('match-sound', GAME+'match_sounds.cpp', 'lambda', 'play'))),
    Flow((GAME+'moves.cpp',), r'\b(?:W|ws|Handler|handlers|register_w|move_w)\b', '71c8acf036504b680718',
         'register_w initializes W::handlers and the match reads the handlers through const W references',
         (('fighter-mode', GAME+'moves.cpp', 'move_w', 'fn'),)),
    Flow((GAME+'reactions.cpp',), r'\b(?:Reaction|reaction|rx|by_address|it)\b', '8d2f92313e275dd46eec',
         'register_reactions populates the map from the Reaction::fn column; react_dispatch reads it',
         (('reactions', GAME+'reactions.cpp', 'react_dispatch', 'second'),)),
    Flow((), r'\b(?:callers|bind_screen_wipe|WipeCaller)\b', '901a30d6281c4ce812ce',
         'callers stores its callback only through bind_screen_wipe; all callers of the setter were checked',
         (('wipe-return', GAME+'screen_wipe.cpp', 'resume_screen_wipe', 'fn'),)),
    Flow((GAME+'strikes.cpp',), r'\b(?:Prog|progs|kProgs|run_prog|shared_action)\b', 'aa290b1f671a3a96909a',
         'the address map stores const pointers to rows of the linked generated kProgs table',
         (('generated-move', GAME+'strikes.cpp', 'run_prog', 'shared_action'),)),
    Flow((), r'\b(?:gsp_block_profile|block_profile)\b|(?:->|\.)\s*(?:observe|started)\b', 'f20c2f0db9eef9d1a37e',
         'the core supplies the initialized block profile; CPU reset preserves its pointer',
         (('profile-observe', GSP, 'gsp_profile_block', 'observe'),
          ('profile-started', GAME+'reactions.cpp', 'hit_stuff', 'started'),
          ('profile-started', CPU, 'dispatch', 'started'))),
    Flow((), r'\b(?:gsp_call_profile|call_profile)\b', '666cd8c3d3fadc6db2f6',
         'the core initializes the profiling record callback; CPU reset preserves the profile pointer',
         (('profile-record', CPU, 'gsp_call', 'record'),)),
    Flow((), r'(?:->|\.)\s*(?:trace|intro_trace|prev_user|prev)\b|\(\s*\*\s*(?:trace|prev)\s*\)',
         '4b4a3c3e5d3f9fed704a',
         'the machine and the core install the trace functions; clearing and resets add no new pointer values',
         (('cpu-trace', CPU, 'gsp_run', 'trace'),
          ('cpu-trace', CORE, 'lambda', 'prev'))),
    Flow((), r'\b(?:dma_draw|sound_byte|vram_read)\b', '3d88c1a1fc11b64d395c',
         'machine callbacks default to null and their only non-null assignments are in core initialization',
         (('dma_draw', MACHINE, 'write16', 'dma_draw'),
          ('sound_byte', MACHINE, 'write16', 'sound_byte'),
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
                if group == 'match-sound' and not site['callee_usr'].startswith('c:@N@wwf@N@game@F@match_sound_action#'):
                    continue
                site.update(status='possible', evidence=flow.explanation, storage_flow=group)
                bound[group] = sorted({target for _, target in candidates})
    report['storage_dispatch_targets'] = bound
