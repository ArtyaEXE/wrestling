"""Map linked source table slots and explicit control transfers to the Release C++ entry registry.

Run after building wwf_engine. No match, input script or saved profile is required.
"""
import argparse
import collections
import csv
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from autonomy_audit import ROOT, executable
from indirect_map import write_indirect_map
from xlat import xgen

xasm = xgen.xasm
xmoves = xgen.xmoves
FIELDS = ('module', 'source', 'owner_label', 'site', 'kind', 'slot', 'operand', 'target',
          'target_module', 'entry_status', 'cpp_entry')


def addr(value):
    return '' if value is None else f'{value:08X}'


def move_programs(path):
    programs = set()
    for table in ('kChains', 'kProgs'):
        body = re.search(r'\b' + table + r'\[\] = \{(.*?)\};', path, re.S)
        if not body:
            raise ValueError(f'missing {table} in moves.inc')
        programs.update(int(v, 16) for v in re.findall(r'\{0x([0-9A-F]+)u,', body[1]))
    return programs


def table_kind(mod, label):
    if mod.name.upper() in xmoves.MODULES:
        if label.endswith('#action_table'):
            return 'button'
        if label.endswith('#mode_table'):
            return 'mode'
        if label.endswith('_smove_table'):
            return 'special_move'
        if label.endswith('_secret_moves'):
            return 'secret_list'
    if mod.name.upper() == 'ANIM' and label.endswith('#ani_commands'):
        return 'anim_opcode'
    return None


def secret_sequences(mod):
    lists = [s for n, s in mod.labels.items() if n.endswith('_secret_moves') and s.sect == '.text']
    if len(lists) != 1:
        raise ValueError(f'{mod.name}: expected one secret move list')
    slots = []
    for st in mod.stmts[lists[0].idx + 1:]:
        if st.kind != 'data' or st.arg[0] != '.long':
            break
        for _, _, value in xasm.data_bytes(mod, st):
            if not value:
                return set(slots[1:])  # slot zero is the held-button function
            slots.append(value)
    raise ValueError(f'{mod.name}: unterminated secret move list')


def animation_dispatch(build, report):
    source = (ROOT / 'engine/src/game/anim.cpp').read_text(encoding='utf-8')
    body = source.split('kCommands[] = {', 1)[1].split('\n};', 1)[0]
    commands = {}
    for opcode, name in re.findall(r'\bCMD(?:_AS|_NAMED)?\((\d+),\s*(\w+),?', body):
        if int(opcode) in commands:
            raise ValueError(f'duplicate animation opcode {opcode}')
        commands[int(opcode)] = name
    probes = set(re.findall(r'^\s*branch anim \(C\+\+\): command (\w+)\s+\d+', report, re.M))
    if not probes or set(commands.values()) != probes:
        raise ValueError('animation command names differ between source and executable')
    symbols = {}
    for line in (build / 'xlat/symbols.txt').read_text().splitlines():
        address, name = line.split()
        symbols.setdefault(name, int(address, 16))  # Machine::init keeps the first spelling
    scripts = source.split('} scripts[] = {', 1)[1].split('};', 1)[0]
    callbacks = {}
    bindings = re.findall(r'\{"([^"]+)",\s*(?:invoke_(?:callback|leaf)<([^},]+)>|(\w+))'
                          r'(?:,\s*nullptr,\s*(try_animation_\w+(?:<ImpactKind::\w+>)?))?\s*[,}]', scripts)
    for symbol, routine, direct, particle in bindings:
        callbacks.setdefault(symbols[symbol], 'anim.cpp: ' + (particle or direct or routine))
    if len(re.findall(r'\{"', scripts)) != len(bindings):
        raise ValueError('unrecognized animation callback binding')
    checks = (ROOT / 'engine/src/game/animation_checks.h').read_text(encoding='utf-8')
    table = checks.split('animation_check_bindings = {{', 1)[1].split('}};', 1)[0]
    bindings = re.findall(r'\{"([^"]+)",\s*AnimationCheck::(\w+)\}', table)
    if not bindings or len(bindings) != len(re.findall(r'\{"', table)):
        raise ValueError('unrecognized animation check binding')
    for symbol, check in bindings:
        callbacks.setdefault(symbols[symbol], 'animation_checks.cpp: ' + check)
    sequences = (ROOT / 'engine/src/game/sequence_handlers.cpp').read_text(encoding='utf-8')
    table = sequences.split('ScriptHandler handlers[] = {', 1)[1].split('};', 1)[0]
    for row in table.strip().splitlines():
        match = re.fullmatch(r'\s*script_handler<([^()]+)>\("([^"]+)"\),', row)
        if not match:
            raise ValueError('unrecognized wrestler sequence binding: ' + row)
        routine, symbol = match.groups()
        callbacks.setdefault(symbols[symbol], 'sequence_handlers.cpp: ' + routine)

    sound_targets = set()
    for filename, table_name, binding in (
        ('progress_effects.cpp', 'poses[] = {', r'\bpose<[^"\n]+?>\("([^"]+)"\)'),
        ('coffin_rise.cpp', 'coffin_scripts[] = {', r'\bcoffin_script<[^"\n]+?>\("([^"]+)"\)'),
        ('match_sounds.cpp', 'actions[] = {', r'\{\s*"([^"]+)"\s*,'),
        ('match_sounds.cpp', 'animation_sounds[] = {', r'\{\s*"([^"]+)"\s*,'),
    ):
        source = (ROOT / 'engine/src/game' / filename).read_text(encoding='utf-8')
        table = source.split(table_name, 1)[1].split('\n};', 1)[0]
        names = re.findall(binding, table)
        if not names or len(names) != len(re.findall(r'"[^"]+"', table)):
            raise ValueError(f'unrecognized animation bindings in {filename}')
        for name in names:
            target = symbols[name]
            if filename == 'match_sounds.cpp':
                if target in callbacks:
                    raise ValueError(f'animation sound {name} also has a different callback binding')
                sound_targets.add(target)
            callbacks.setdefault(target, f'{filename}: {name}')

    # is_move_handler checks the installed entry, so entries present only in the
    # generated program table, or overridden by another native, do not qualify.
    programs = move_programs((build / 'xlat/moves.inc').read_text())
    for address in re.findall(r"^native (?:a JJXM chain|a wrestler's move) \(C\+\+\)\s+ran\s+\d+, original ran \d+ at ([0-9A-F]{8})$", report, re.M):
        target = int(address, 16)
        if target not in programs:
            raise ValueError(f'registered move entry {address} is missing from the generated table')
        if target in sound_targets:
            raise ValueError(f'animation sound {address} is also a registered move entry')
        callbacks.setdefault(target, 'strikes.cpp: run_move')
    return commands, callbacks


def write_map(asm, build, out):
    _, instructions = xgen.code_of(asm)
    aliases = xgen.padding_aliases(asm, instructions)
    programs = move_programs((build / 'xlat/moves.inc').read_text())
    exe = executable(build)
    registry = out / 'registry.report'
    subprocess.run([exe, '--headless', '0', '--cmos', '', '--report', registry],
                   cwd=build, stdout=subprocess.DEVNULL, check=True)
    report = registry.read_text()
    registered = {int(a, 16): name.rstrip() for name, a in re.findall(
        r'^native (.*?)\s+ran\s+\d+, original ran \d+ at ([0-9A-F]{8})$', report, re.M)}
    if not registered:
        raise ValueError('empty Release registry')

    commands, callbacks = animation_dispatch(build, report)

    def row(mod, st, owner, site, kind, operand, target, slot=None):
        resolved = aliases.get(target, target)
        destination = instructions.get(resolved)
        if kind == 'anim_opcode' and slot in commands:
            status, entry = 'opcode_cpp', f'anim.cpp: command_table[{slot}] ({commands[slot]})'
        elif kind == 'ani_code' and target in callbacks:
            status, entry = 'callback_cpp', callbacks[target]
        elif resolved in registered:
            status, entry = 'registered', registered[resolved]
        elif resolved in programs:
            status, entry = 'move_program', 'strikes.cpp: run_move'
        elif destination:
            status, entry = 'inspect_caller', ''
        elif target is None:
            status, entry = 'dynamic', ''
        elif kind == 'secret_sequence' or (target == 0 and kind in ('secret_list', 'special_move')):
            status, entry = 'data' if target else 'terminator', ''
        else:
            status, entry = 'unknown_target', ''
        return (mod.name, st.loc, owner, addr(site), kind, slot, operand, addr(target),
                destination[0].name if destination else '', status, entry)

    counts = collections.Counter()
    with (out / 'tables.tsv').open('w', encoding='utf-8', newline='') as tf, (
            out / 'transfers.tsv').open('w', encoding='utf-8', newline='') as ef:
        tables = csv.writer(tf, delimiter='\t', lineterminator='\n')
        edges = csv.writer(ef, delimiter='\t', lineterminator='\n')
        tables.writerow(FIELDS)
        edges.writerow(FIELDS)
        for mod in asm.modules:
            fighter = mod.name.upper() in xmoves.MODULES
            sequences = secret_sequences(mod) if fighter else set()
            owner, kind, callback_at = '', None, None
            secret_action_targets = set()
            action_targets = []
            animation_targets = []
            opcode_slots = set()
            for st in mod.stmts:
                if mod.bases.get(st.sect, 0) < xasm.IMAGE_BASE:
                    continue
                if st.kind == 'label':
                    if not st.arg.startswith('__here'):
                        owner = st.arg
                        kind = table_kind(mod, owner)
                        if kind:
                            table_start = mod.label_value(owner)
                        if mod.label_value(owner) in sequences:
                            kind = 'secret_action'
                    continue
                pc = mod.pc_of(st)
                if st.kind == 'insn':
                    kind = None
                    op, operands = st.arg
                    target = xgen.target(mod, st, pc)
                    if target is not None or xgen.TRANSFER.fullmatch(op):
                        edges.writerow(row(mod, st, owner, pc, op, ','.join(operands), target))
                    elif op == 'movi' and mod.relocatable(operands[0], st.idx):
                        value = mod.eval_expr(operands[0], st.idx, pc) & 0xffffffff
                        if aliases.get(value, value) in instructions:
                            edges.writerow(row(mod, st, owner, pc, 'code_immediate', operands[0], value))
                if st.kind != 'data':
                    continue
                directive, operands = st.arg
                if directive == '.word' and operands and ('SEQ' in mod.name.upper() or operands[-1].upper() == 'ANI_CODE'):
                    if mod.eval_expr(operands[-1], st.idx) & 0xffff == xmoves.ANI_CODE:
                        callback_at = pc + st.size
                if directive != '.long':
                    continue
                for (offset, _, value), operand in zip(xasm.data_bytes(mod, st), operands):
                    site = pc + offset
                    slot_kind = 'ani_code' if site == callback_at else kind
                    if slot_kind == 'secret_list' and value:
                        slot_kind = 'secret_sequence' if value in sequences else 'secret_condition'
                    if not slot_kind:
                        if aliases.get(value, value) not in instructions or not mod.relocatable(operand, st.idx):
                            continue
                        slot_kind = 'code_pointer'
                    if slot_kind in ('secret_action', 'secret_condition'):
                        secret_action_targets.add(value)
                    if slot_kind in ('mode', 'button'):
                        action_targets.append(value)
                    if slot_kind == 'ani_code':
                        animation_targets.append(value)
                    slot = (site - table_start) // 32 if kind and kind != 'secret_action' else None
                    if slot_kind == 'anim_opcode':
                        opcode_slots.add(slot)
                    record = row(mod, st, owner, site, slot_kind, operand, value, slot)
                    tables.writerow(record)
                    counts[slot_kind, record[-2]] += 1
            if fighter and secret_action_targets != xmoves.secret_entries(mod):
                raise ValueError(f'{mod.name}: secret targets differ from the move generator')
            if fighter and collections.Counter(action_targets) != collections.Counter(xmoves.action_tables(mod)):
                raise ValueError(f'{mod.name}: action table slots differ from the move generator')
            if mod.name.upper() == 'ANIM' and not commands.keys() <= opcode_slots:
                raise ValueError('C++ animation command outside the original opcode table')
            if 'SEQ' in mod.name.upper() and animation_targets != xmoves.ani_code_targets(mod):
                raise ValueError(f'{mod.name}: animation targets differ from the move generator')
    with (out / 'summary.tsv').open('w', encoding='utf-8', newline='') as f:
        w = csv.writer(f, delimiter='\t', lineterminator='\n')
        w.writerow(('kind', 'entry_status', 'slots'))
        for (kind, status), total in sorted(counts.items()):
            w.writerow((kind, status, total))
    print('table slots', sum(counts.values()))


def write_indexes(out, rom):
    with (out / 'tables.tsv').open(encoding='utf-8', newline='') as f:
        rows = list(csv.DictReader(f, delimiter='\t'))
    groups = collections.defaultdict(list)
    actions = {}
    for row in rows:
        if row['entry_status'] in ('inspect_caller', 'unknown_target'):
            groups[row['kind'], row['target']].append(row)
        if row['kind'] == 'secret_action':
            actions[row['site']] = row
    with (out / 'open-table-targets.tsv').open('w', encoding='utf-8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(('kind', 'target', 'target_module', 'sites', 'first_operand', 'first_source'))
        for (kind, address), sites in sorted(groups.items()):
            first = sites[0]
            writer.writerow((kind, address, first['target_module'], len(sites), first['operand'], first['source']))

    with (out / 'secret-inputs.tsv').open('w', encoding='utf-8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(('module', 'source', 'slot', 'sequence', 'word_pairs', 'window', 'action', 'target', 'cpp_entry'))
        for row in rows:
            if row['kind'] != 'secret_sequence':
                continue
            offset = (int(row['target'], 16) - xasm.IMAGE_BASE) // 8
            pairs = []
            while True:
                word, = struct.unpack_from('<H', rom, offset)
                offset += 2
                if word & 0x8000:
                    break
                mask, = struct.unpack_from('<H', rom, offset)
                offset += 2
                pairs.append(f'{word:04X}/{mask:04X}')
            target, = struct.unpack_from('<I', rom, offset)
            action = actions[addr(xasm.IMAGE_BASE + offset * 8)]
            if action['target'] != addr(target):
                raise ValueError(f"{row['source']}: secret action differs between source and ROM")
            writer.writerow((row['module'], row['source'], row['slot'], row['operand'], ' '.join(pairs),
                             word & 0x7fff, action['operand'], action['target'], action['cpp_entry']))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build/engine')
    parser.add_argument('--out', type=Path, default=ROOT / 'build/source-map')
    args = parser.parse_args()
    build, out = args.build.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    asm = xasm.assemble(extras=str(ROOT / 'tools/xlat/fixes.txt'))
    rom, _ = xasm.image(asm)
    if rom != (build / 'xlat/rom.bin').read_bytes():
        raise ValueError('source image differs from the Release build')
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        staging = Path(tmp)
        write_map(asm, build, staging)
        write_indexes(staging, rom)
        write_indirect_map(asm, build, staging, rom)
        (staging / 'hashes.txt').write_text(
            f'rom.bin {hashlib.sha256(rom).hexdigest()}\n'
            f'wwf_engine {hashlib.sha256(executable(build).read_bytes()).hexdigest()}\n')
        for path in staging.iterdir():
            path.replace(out / path.name)


if __name__ == '__main__':
    main()
