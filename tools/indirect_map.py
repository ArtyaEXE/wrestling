"""Resolve source-backed register dispatches and audit the first instruction reached by ANI_CODE."""
import collections
import csv
import re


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
    for mod in asm.modules:
        for st in mod.stmts:
            if st.kind != 'insn' or st.arg[0] != 'move':
                continue
            args = [arg.lower() for arg in st.arg[1]]
            if len(args) != 3 or args[1:] != ['*a13(code_addr)', 'l']:
                continue
            index = st.idx - 1
            while index >= 0 and mod.stmts[index].kind == 'label':
                index -= 1
            prev = mod.stmts[index]
            value, operand, origin = '', '', 'unresolved'
            if prev.kind == 'insn' and prev.arg[0] == 'movi' and prev.arg[1][1].lower() == args[0]:
                operand = prev.arg[1][0]
                target = mod.eval_expr(operand, prev.idx) & 0xffffffff
                value = f'{target:08X}'
                origin = 'immediate' if index == st.idx - 1 else 'fallthrough_at_label'
                candidates.append((target, operand))
            writers.append((mod.name, st.loc, f'{mod.pc_of(st):08X}', origin, value, operand))
    write_rows(out / 'code-addr-writers.tsv', ('module', 'source', 'store_site', 'origin', 'value', 'operand'), writers)
    return candidates


def write_indirect_map(asm, build, out):
    tables = read_rows(out / 'tables.tsv')
    kinds = collections.defaultdict(list)
    for row in tables:
        kinds[row['kind']].append(row)
    write_callback_routes(build, out, kinds['ani_code'])
    field_candidates = code_addr_writers(asm, out)
    modules = {m.name: m for m in asm.modules}
    instructions = {(m.name, f'{m.pc_of(st):08X}'): st for m in asm.modules for st in m.stmts if st.kind == 'insn'}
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
                source, table, slots = 'field_writer_candidates', 'CODE_ADDR', field_candidates
            if kind:
                source, table = 'source_table_family', kind
                slots = [(int(r['target'], 16), r['operand']) for r in kinds[kind]]
        distinct = {}
        for target, operand in slots:
            distinct.setdefault(target, operand)
        sites.append((site, row['source'], row['kind'], reg, source, table, len(slots), len(distinct)))
        for target, operand in sorted(distinct.items()):
            targets.append((site, row['source'], table, f'{target:08X}', operand))
    write_rows(out / 'indirect-sites.tsv', ('site', 'source', 'instruction', 'register', 'origin', 'table',
                                           'declared_slots', 'distinct_values'), sites)
    write_rows(out / 'indirect-targets.tsv', ('site', 'source', 'table', 'declared_value', 'operand'), targets)
