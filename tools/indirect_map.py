"""Resolve source-backed register dispatches and audit the first instruction reached by ANI_CODE."""
import collections
import csv
import re
import struct

from xlat import xgen
from indirect_review import reviewed_sites
from process_wakes import process_wakes
from autonomy_audit import ROOT


def read_rows(path):
    with path.open(encoding='utf-8', newline='') as f:
        return list(csv.DictReader(f, delimiter='\t'))


def write_rows(path, fields, rows):
    with path.open('w', encoding='utf-8', newline='') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(fields)
        writer.writerows(rows)


def write_callback_routes(build, out, callbacks):
    # Distinguish an address with a native hook from an entry whose first block is always translated.
    entries = {}
    pattern = re.compile(r'case 0x([0-9A-F]+)u:.*?GSP_ENTER\(c, 0x\1u,')
    for module in {row['target_module'] for row in callbacks}:
        generated = build / 'xlat' / f'gsp_{module.upper()}.c'
        for line in generated.read_text().splitlines():
            match = pattern.search(line)
            if match:
                entries[match[1]] = 'GSP_NATIVE' in match[0]
    groups = collections.defaultdict(list)
    for row in callbacks:
        groups[row['target']].append(row)
    routes = []
    for target, sites in sorted(groups.items()):
        first = sites[0]
        status = first['entry_status']
        if status == 'callback_cpp':
            route = 'direct_cpp'
        elif target not in entries:
            route = 'inspect_entry'
        elif status == 'registered' and entries[target]:
            route = 'machine_native_hook'
        else:
            # game::call dispatches to this PC. Only a registered hook can take over before GSP_ENTER.
            route = 'translated_entry'
        routes.append((target, first['target_module'], first['operand'], len(sites), route, first['source']))
    write_rows(out / 'animation-routes.tsv', ('target', 'module', 'operand', 'sites', 'route', 'first_source'), routes)


def indexed_table(mod, index, register):
    # A bit-addressed table base is added to the index, then the long at that address is dispatched.
    prefix = mod.stmts[max(0, index - 2):index]
    if len(prefix) != 2 or any(st.kind != 'insn' for st in prefix):
        return None
    (add, args), (load, load_args) = (st.arg for st in prefix)
    if add != 'addi' or len(args) != 2 or args[1].lower() != register:
        return None
    if load != 'move' or [a.lower() for a in load_args] != ['*' + register, register, 'l']:
        return None
    label = args[0]
    if label not in mod.labels:
        return None
    slots = []
    for st in mod.stmts[mod.labels[label].idx + 1:]:
        if st.kind != 'data' or st.arg[0] != '.long':
            break
        for operand in st.arg[1]:
            slots.append((mod.eval_expr(operand, st.idx) & 0xffffffff, operand))
    return (label, slots) if slots else None


def code_addr_writers(asm, out):
    writers, candidates = [], []
    dead_jump = None
    incoming = set()
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind != 'insn':
                continue
            if st.arg[0] != 'move':
                target = xgen.target(mod, st, mod.pc_of(st))
                if target is not None:
                    incoming.add(target)
                continue
            args = [arg.lower() for arg in st.arg[1]]
            field = re.fullmatch(r'\*[ab]\d+\((.+)\)', st.arg[1][1], re.I)
            if not field or mod.eval_expr(field[1], st.idx) != 0x430:
                continue
            if args[1:] != ['*a13(code_addr)', 'l']:
                raise ValueError(f'{st.loc}: inspect additional write at CODE_ADDR offset')
            index = st.idx - 1
            while index >= 0 and mod.stmts[index].kind == 'label':
                index -= 1
            prev = mod.stmts[index]
            value, operand, origin = '', '', 'unresolved'
            if prev.kind == 'insn' and prev.arg[0] == 'movi' and prev.arg[1][1].lower() == args[0]:
                operand = prev.arg[1][0]
                target = mod.eval_expr(operand, prev.idx) & 0xffffffff
                value = f'{target:08X}'
                origin = 'immediate'
                if index != st.idx - 1:
                    label = mod.stmts[st.idx - 1].arg
                    jumps = [p for p in mod.stmts if p.kind == 'insn' and label in p.arg[1]]
                    if (not label.endswith('#contx') or len(jumps) != 1 or jumps[0].arg[0] != 'jruc'
                            or mod.stmts[jumps[0].idx - 1].arg[0] != 'jruc'):
                        raise ValueError(f'{st.loc}: inspect incoming control flow to {label}')
                    dead_jump = mod.pc_of(jumps[0])
                    origin = 'immediate_after_dead_jump'
                candidates.append((target, operand))
            writers.append((mod.name, st.loc, f'{mod.pc_of(st):08X}', origin, value, operand))
    if dead_jump is None or dead_jump in incoming or any(not w[4] for w in writers):
        raise ValueError('unresolved CODE_ADDR writer or reachable alternate branch')
    write_rows(out / 'code-addr-writers.tsv', ('module', 'source', 'store_site', 'origin', 'value', 'operand'), writers)
    return candidates


def drone_direct_calls(code):
    """The DS_CALL targets execute_script_code answers itself: the comparison and the call, together.

    A source that kept the address comparison but dropped the call must not count: the block would
    then be dispatched to the machine, and the route table has to say so.
    """
    return {name for name in ('chrg', 'chkrun') if f'step->first == S2.{name}) {name}(t);' in code}

def drone_routes(asm, build, out, rom):
    """Read the expanded commands and their linked operands before consulting C++."""
    mod = next(m for m in asm.modules if m.name == 'drone')
    code = (ROOT / 'engine/src/game/drone.cpp').read_text(encoding='utf-8')
    bindings = re.search(r'^    const ScriptCode bindings\[\] = \{(.*?)\};', code, re.M | re.S)
    if not bindings:
        raise ValueError('cannot locate the drone script registration table')
    bound = set(re.findall(r'\{s\("(DRONE::[^"]+)"\)', bindings[1]))
    declared = {address: name for address, name, _ in xgen.drone_script_sites(asm, 'ds_code')}
    report = (out / 'registry.report').read_text()
    registered = set(re.findall(r'^native .* at ([0-9A-F]{8})$', report, re.M))
    symbols = {}
    for line in (build / 'xlat/symbols.txt').read_text().splitlines():
        address, name = line.split()
        symbols.setdefault(name, int(address, 16))
    direct_calls = drone_direct_calls(code)
    rows, calls = [], []
    for st in mod.stmts:
        macro = re.search(r'>(ds_call|ds_code):1$', str(st.loc), re.I)
        if not macro:
            if st.kind == 'data' and st.arg[0] == '.word':
                for _, _, word in xgen.xasm.data_bytes(mod, st):
                    if word in (0x8005, 0x8000):
                        raise ValueError(f'{st.loc}: inspect unclassified drone call/code word')
            continue
        site = mod.pc_of(st)
        offset = (site - xgen.xasm.IMAGE_BASE) // 8
        command = macro[1].lower()
        opcode, = struct.unpack_from('<H', rom, offset)
        if opcode != (0x8005 if command == 'ds_call' else 0x8000):
            raise ValueError(f'{st.loc}: unexpected drone opcode {opcode:04X}')
        if command == 'ds_call':
            target, = struct.unpack_from('<I', rom, offset + 2)
            operand = mod.stmts[st.idx + 1]
            if operand.kind != 'data' or operand.arg[0] != '.long':
                raise ValueError(f'{st.loc}: missing drone call operand')
            name, = operand.arg[1]
            calls.append((target, name))
            direct = name in {'drone_' + leaf for leaf in direct_calls}
        else:
            target = site + st.size
            name = declared[target]
            direct = name in bound
        if symbols.get(name) != target:
            raise ValueError(f'{st.loc}: build symbol differs from linked source')
        route = 'direct_cpp' if direct else 'machine_dispatch'
        rows.append((st.loc.split('>')[0], f'{site:08X}', command, name, f'{target:08X}', route,
                     int(f'{target:08X}' in registered)))
    write_rows(out / 'drone-routes.tsv', ('source', 'site', 'command', 'operand', 'target', 'route', 'registered'), rows)
    return calls


def write_indirect_map(asm, build, out, rom):
    tables = read_rows(out / 'tables.tsv')
    kinds = collections.defaultdict(list)
    for row in tables:
        kinds[row['kind']].append(row)
    write_callback_routes(build, out, kinds['ani_code'])
    drone_calls = drone_routes(asm, build, out, rom)
    field_candidates = code_addr_writers(asm, out)
    modules = {m.name: m for m in asm.modules}
    instructions = {(m.name, f'{m.pc_of(st):08X}'): st for m in asm.modules for st in m.stmts if st.kind == 'insn'}
    reviewed = reviewed_sites(asm, rom, tables)
    wakes = process_wakes(asm, rom, tables)
    write_rows(out / 'process-wakes.tsv', ('source', 'producer', 'routine', 'basis', 'target', 'operand'), wakes)
    unknown = [row[0] for row in wakes if row[3] == 'inspect_A7']
    if unknown:
        raise ValueError(f'inspect unresolved process constructors: {unknown}')
    reviewed['FF8185C0'] = ('process_lifecycle', 'PWAKE',
                             [(int(target, 16), operand) for _, _, _, _, target, operand in wakes if target],
                             'MPROC.ASM:180-239,432-449: constructors or timed wakes; SM_RESET_ADDRESS restores a previously created special move.')

    sites, targets = [], []
    for row in read_rows(out / 'transfers.tsv'):
        if row['kind'] not in ('jump', 'call') or row['entry_status'] != 'dynamic':
            continue
        module, site = row['module'], row['site']
        mod = modules[module]
        st = instructions[module, site]
        reg = row['operand'].lower()
        owner = row['owner_label'].lower()
        source = 'unresolved'
        table = ''
        slots = []
        indexed = indexed_table(mod, st.idx, reg)
        if indexed:
            table, slots = indexed
            source = 'indexed_longs'
        else:
            # Operand provenance checked against the original routines. The sets describe the scanned sources.
            kind = None
            prev = mod.stmts[st.idx - 1]
            load = [a.lower() for a in prev.arg[1]] if prev.kind == 'insn' and prev.arg[0] == 'move' else []
            if module == 'anim' and owner == '_ani_code' and reg == 'a0':
                prefix = mod.stmts[st.idx - 3:st.idx]
                if all(p.kind == 'insn' and p.arg[0] == 'move' for p in prefix):
                    operands = [[a.lower() for a in p.arg[1]] for p in prefix]
                    if operands == [['*a4+', reg, 'l'], ['a4', '*a10(oanipc)', 'l'], ['a10', '-*sp', '1']]:
                        kind = 'ani_code'
            elif module == 'wrestle' and owner == 'check_secret_moves' and load == ['*a11+', reg, 'l']:
                kind = 'secret_condition'
            elif module == 'wrestle' and owner.endswith('#match') and load == ['*a2', reg, 'l']:
                kind = 'secret_action'
            elif load == ['*a13(code_addr)', reg, 'l']:
                source, table, slots = 'waitanim_continuations', 'CODE_ADDR', field_candidates
            elif module == 'drone' and owner.endswith('#naib') and load == ['*a9+', reg, 'l']:
                source, table, slots = 'source_table_family', 'DS_CALL', drone_calls
            if kind:
                source, table = 'source_table_family', kind
                slots = [(int(r['target'], 16), r['operand']) for r in kinds[kind]]
        condition = ''
        declared = len(slots)
        if indexed:
            if table.endswith('#action_table'):
                condition = 'Five button bits index 0..31 after mode-specific input gates.'
                if len(slots) != 32:
                    raise ValueError(f'{site}: button mask and table length differ')
            elif table.endswith('#mode_table'):
                condition = 'PLYRMODE indexes the fighter state table, legal states 0..25.'
                if len(slots) != 26:
                    raise ValueError(f'{site}: unexpected mode table length')
            elif table == 'z_t':
                condition = 'BAKGND.ASM:662-674 rejects Z below 80 or above 99 before computing Z-80.'
                slots = slots[:20]
            elif table.endswith(('#init_addr', '#code_addr')):
                condition = 'Playable WRESTLERNUM is 0..6 or 8 (Lex); index 7 is skipped in selection.'
                slots = [slots[i] for i in (*range(7), 8)]
            elif table.endswith('#walk_table'):
                condition = 'MOVE_DIR is the low four directional bits, including contradictory directions.'
            elif table == '_SecurityFunctions':
                condition = 'MAIN RemapIO sets A1=0 before TRAP 3.'
            elif module == 'dcssound':
                condition = 'Low command byte 1..5 in a tune record; subtract 1 before indexing.'
            elif module == 'crowd':
                condition = 'CANI command word with bit 15 set; the six linked opcodes index 0..5.'
            elif module == 'special':
                condition = 'Debris animation command ordinal in the 15-entry ASP table.'
            elif module == 'anim':
                condition = 'Low byte of an animation command, 131 linked command ordinals.'
            else:
                raise ValueError(f'{site}: inspect new indexed dispatch')
        elif source == 'waitanim_continuations':
            condition = 'WAITANIM and MODE_END_BIT: the four WRESTLE2 SETMODE WAITANIM sites set CODE_ADDR.'
        elif source == 'source_table_family':
            condition = {'ani_code': 'ANI_CODE opcode consumes its following long.',
                         'secret_condition': 'First nonzero test pointer in the fighter secret list.',
                         'secret_action': 'Input sequence matched within its window, consume the final action pointer.',
                         'DS_CALL': 'DRONE DS_CALL opcode consumes its following long.'}[table]
        if site in reviewed:
            if source != 'unresolved':
                raise ValueError(f'{site}: duplicate recovered and reviewed target rules')
            source, table, slots, condition = reviewed.pop(site)
            declared = len(slots)
            if not slots and source != 'cabinet_only':
                raise ValueError(f'{site}: empty target family {table}')
        distinct = {}
        for target, operand in slots:
            distinct.setdefault(target, operand)
        sites.append((site, row['source'], row['kind'], reg, source, table, declared, len(distinct), condition))
        for target, operand in sorted(distinct.items()):
            targets.append((site, row['source'], table, f'{target:08X}', operand))
    if reviewed:
        raise ValueError(f'reviewed instructions missing in linked source: {sorted(reviewed)}')
    write_rows(out / 'indirect-sites.tsv', ('site', 'source', 'instruction', 'register', 'origin', 'table',
                                           'declared_slots', 'distinct_values', 'condition'), sites)
    write_rows(out / 'indirect-targets.tsv', ('site', 'source', 'table', 'declared_value', 'operand'), targets)
