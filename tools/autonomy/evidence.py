"""Attach matched-route observations without promoting reference visits to native instruction coverage."""
from collections import Counter, defaultdict, deque
from pathlib import Path
import csv
import hashlib
import re

from build_env import ROOT


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def scenarios(directory, report):
    refs, player, commands = defaultdict(list), defaultdict(list), defaultdict(list)
    for path in sorted(directory.glob('*.report')):
        scene=path.stem
        text=path.read_text(encoding='utf8')
        frames=int(re.match(r'matched frames (\d+)',text)[1])
        counters={k:int(v) for k,v in re.findall(r'^CPU (frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$',text,re.M)}
        if len(counters)!=4: raise ValueError(f'missing CPU counters in {path}')
        blocks=path.with_suffix('.blocks')
        for line in blocks.read_text().splitlines():
            addr,count,_=line.split(' ',2)
            if int(count): refs[addr].append(scene)
        for hits,addr in re.findall(r'^native .+? ran\s+(\d+), original ran \d+ at ([0-9A-F]+)$',text,re.M):
            if int(hits): player[addr].append(scene)
        for cmd,hits in re.findall(r'branch anim \(C\+\+\): command (\w+)\s+(\d+)',text):
            if int(hits): commands[cmd].append([scene,int(hits)])
        report['scenarios'][scene]=dict(frames=frames,counters=counters,report_sha256=digest(path),
                                        reference_blocks_sha256=digest(blocks))
    expected={f'{w}_{mode}' for w in ('TAKER','RAZOR','YOKO','BAM','BRET','DOINK','SHAWN','LEX')
              for mode in ('solo','versus','rumble')} | {'win','expire','continue','championship'}
    if report['scenarios'].keys()!=expected:
        raise ValueError(f'scenario set mismatch: {expected ^ report["scenarios"].keys()}')
    return dict(reference=refs,player=player,commands=commands)


# The game's fixed-width memory access: the CPU's primitives and the game's own wrappers over them
# (game/ram_access.h). A callback flow may end at either spelling; the route is reported at the
# canonical read/write pair.
READ_ACCESS = ('gsp_rd', 'read_raw', 'load_field', 'rd_word', 'rd_long')
WRITE_ACCESS = ('gsp_wr', 'write_raw', 'store_field', 'wr_word', 'wr_long', 'push_word', 'pop_word')


def memory_leaf(name, target):
    """The canonical read/write class of an access call, by the definition it resolves to."""
    if name in READ_ACCESS:
        usr = 'c:gsp.h@F@gsp_rd#' if name == 'gsp_rd' else f'c:@N@wwf@N@game@F@{name}#'
        return 'gsp_rd' if target.startswith(usr) else None
    if name in WRITE_ACCESS:
        usr = 'c:gsp.h@F@gsp_wr#' if name == 'gsp_wr' else f'c:@N@wwf@N@game@F@{name}#'
        return 'gsp_wr' if target.startswith(usr) else None
    return None


def cursor_memory_route(report, command, hits, edges, memory=('gsp_rd', 'gsp_wr')):
    """Follow the cursor callback through the AST down to fixed-width memory I/O."""
    callbacks = report['callback_sources'].get('animation-direct', ())
    definitions = edges.keys() | {target for _, target in callbacks}
    roots = [key for key in definitions if f'@F@{command}#' in key and 'AnimationCursor' in key]
    if len(roots) != 1:
        raise ValueError(f'cannot identify the cursor entry for {command}')
    pending = list(roots)
    visited = set()
    leaves = set()
    while pending:
        caller = pending.pop()
        if caller in visited:
            continue
        visited.add(caller)
        for target, name in edges.get(caller, ()):
            leaf = memory_leaf(name, target)
            if leaf:
                leaves.add(leaf)
            elif target in edges or name in ('s32', 'signed_value', 'significant_bits', 'signed_ratio', 'unsigned_ratio'):
                pending.append(target)
            elif target.startswith('c:@N@wwf@N@native@F@hit#'):
                pending.append(target)  # test probe counter
            else:
                raise ValueError(f'unreviewed {command} callback edge: {caller} -> {target}')
    sites = [s['location'] for s in report['sites'] if s['usr'] in visited]
    if sites or leaves != set(memory):
        raise ValueError(f'{command} has unresolved machine dependencies: {sites}, leaves={leaves}')
    return dict(functions=sorted(visited), memory_boundary=sorted(leaves), hits=hits)


def witnesses(report,obs,edges):
    src='engine/src/game/animation_motion.cpp'
    motion=(ROOT/src).read_text().splitlines()
    anim=(ROOT/'engine/src/game/anim.cpp').read_text()
    # Only the unconditional A4 read before select_opponent is certified here.
    # Other accesses in the function can depend on data, even on a route with hits.
    observed=[]
    for code,cmd,func,increment in [(96,'ani_slideatopp','slide_at_opponent',128),
                                    (8,'ani_leapatopp','leap_at_opponent',160),
                                    (39,'ani_leapatpos',None,None)]:
        if f'CMD({code}, {cmd})' in anim:
            try:
                evidence = cursor_memory_route(report, cmd, obs['commands'].get(cmd, []), edges)
                if code == 96:
                    report['slide_cursor'] = evidence
                else:
                    report.setdefault('leap_cursors', {})[cmd] = evidence
            except ValueError as changed:
                report['gaps'].append(dict(location=src, reason=str(changed)))
            continue
        if func is None:
            continue
        prefix=f'void {func}(gsp_t *c)\\n{{\\n    auto &r=c->r;\\n    wr_long(c,r[A10]+script_pc,r[A14]=r[A4]+{increment});'.replace('\\n','\n')
        binding=f'CMD_AS({code}, {cmd}, [](gsp_t *c){{ {func}(c);'
        if prefix not in '\n'.join(motion) or binding not in anim or 'const auto next = entry.fn(c);' not in anim:
            report['gaps'].append(dict(location=src,reason=f'revalidate changed witness {func}'))
            continue
        line=motion.index(prefix.splitlines()[0])+4
        sites=[s for s in report['sites'] if s['location'].startswith(f'{src}:{line}:') and
               s['owner']==func and s['family']=='register-index' and s['operand']=='4']
        if len(sites)!=1: raise ValueError('typed A4 witness missing: '+func)
        site=sites[0]
        hits=obs['commands'].get(cmd,[])
        path=['game animation tick','read_script',f'command_table[{code}]',func,'A4 read via gsp::r alias']
        report['witnesses'].append(dict(location=site['location'],path=path,probe=cmd,hits=hits))
        if hits:
            site.update(status='confirmed',evidence='command probe + unconditional typed read before first branch',
                        scenarios=[s for s,n in hits],path=path)
            observed.append(site['usr'])
    groups = {
        'velocity_cursors': [(13, 'ani_bounce'), (23, 'ani_min_yvel'), (24, 'ani_attachvel'),
                             (40, 'ani_zero_xzvels'), (48, 'ani_set_zvel'), (110, 'ani_setoppvels')],
        'state_cursors': [(5, 'ani_set_yvel'), (12, 'ani_xflip'), (15, 'ani_gravity_on'), (16, 'ani_gravity_off'),
                          (21, 'ani_offset'), (49, 'ani_checkword'), (51, 'ani_setword'), (54, 'ani_clr_stars'),
                          (58, 'ani_clr_status'), (97, 'ani_clr_butcount'), (104, 'ani_safe_time'), (107, 'ani_setlong'),
                          (125, 'ani_ground'), (127, 'ani_scroll_ctrl'), (128, 'ani_clear_climb'), (130, 'ani_setflag')],
        'branch_cursors': [(29, 'ani_ifstatus'), (45, 'ani_ifnotstatus'), (70, 'ani_ifoppmode'),
                           (72, 'ani_ifnohitblock'), (83, 'ani_ifblocked'), (88, 'ani_if_butcount_ge'),
                           (89, 'ani_if_butcount_lt'), (90, 'ani_if_rptcount'), (91, 'ani_ifnot_rptcount'),
                           (119, 'ani_if_rptcount_ge'), (120, 'ani_if_rptcount_lt')],
        'continuation_cursors': [(0, 'ani_zip'), (1, 'ani_repeat'), (17, 'ani_goto'), (25, 'ani_throw1'),
                                 (32, 'ani_changeanim'), (43, 'ani_zip_43'), (47, 'ani_clr_damage'),
                                 (60, 'ani_max_x'), (61, 'ani_max_z'), (62, 'ani_max_y_vel'),
                                 (118, 'ani_changeanim_tbl')],
        'orientation_cursors': [(33, 'ani_faceup'), (34, 'ani_facedown'), (50, 'ani_face'),
                                (82, 'ani_oppoffset'), (85, 'ani_setoppfacing'), (106, 'ani_xflip_opp'),
                                (109, 'ani_xflip_tbl'), (112, 'ani_set_opp_xvel'), (129, 'ani_opp_face')],
        'attachment_cursors': [(9, 'ani_attach'), (10, 'ani_detach'), (18, 'ani_attachz'),
                               (68, 'ani_waithitopp'), (80, 'ani_setoppmode'), (81, 'ani_clroppmode'),
                               (105, 'ani_setopp_plyrmode'), (113, 'ani_set_attach')],
        'attack_cursors': [(6, 'ani_attack_on'), (7, 'ani_attack_off'), (14, 'ani_attack_on_z'),
                           (99, 'ani_dec_rptcount'), (117, 'ani_startattack')],
        'effect_cursors': [(19, 'ani_slowmo')],
        'attached_image_cursors': [(69, 'ani_attchimage'), (124, 'ani_attchimage2')],
        'recovery_cursors': [(52, 'ani_getup'), (76, 'ani_opp_getup'), (108, 'ani_immobilize')],
        'arena_cursor': [(123, 'ani_set_idiot')],
    }
    for group, commands in groups.items():
        for code, cmd in commands:
            skip = code in (0, 25, 43, 47, 60, 61, 62)
            handler = 'ani_zip' if skip else cmd
            binding = f'CMD({code}, {cmd})' if handler == cmd else f'CMD_AS({code}, {cmd}, {handler})'
            if binding not in anim:
                continue
            memory = ('gsp_rd', 'gsp_wr')
            if skip:
                memory = ()
            elif code in (40, 54, 97, 123, 128):
                memory = ('gsp_wr',)
            elif code in (1, 17, 29, 45, 72, 83, 119, 120):
                memory = ('gsp_rd',)
            try:
                evidence = cursor_memory_route(report, handler, obs['commands'].get(cmd, []), edges, memory)
                report.setdefault(group, {})[cmd] = evidence
            except ValueError as changed:
                report['gaps'].append(dict(location='engine/src/game/anim.cpp', reason=str(changed)))
    # Distinguish a potential (possibly guarded) static call chain from an execution witness.
    roots=set(observed)
    # An entry point need not contain a machine access itself. Keep callers
    # from the full AST graph even if they have no row in the debt inventory.
    roots.update(key for key in edges if re.match(r'^c:@F@(main|SDL_main|WinMain)(?:#|$)', key))
    for site in report['sites']:
        if site['owner'] in ('main','SDL_main','WinMain') and site['usr']: roots.add(site['usr'])
    potential_paths(report, roots, edges)


def bind_registry_dispatch(report):
    sites = report['sites']
    complete = (not report['link']['missing_compile_commands'] and all(u['ast_ok'] for u in report['units'])
                and not any(s['family'] == 'unresolved-registration' for s in sites))
    entries = sorted({s['callee_usr'] for s in sites if s['family'] == 'registered-callback'})
    if complete and entries:
        report['registry_dispatch_targets'] = entries
        for site in sites:
            if site['family'] == 'registry-indirect-call':
                site.update(status='possible', evidence='typed native lookup; targets bounded by analysed registry registrations',
                            target_set='registry_dispatch_targets')

    link = report['link_checks']
    if link['game_modules'] or link['game_archive'] or not any(
        u['ast_ok'] and u['source'] == 'engine/src/machine/no_translated_modules.cpp' for u in report['units']
    ):
        return
    stub = (ROOT/'engine/src/machine/no_translated_modules.cpp').read_text(encoding='utf8')
    cpu = (ROOT/'engine/src/machine/cpu.cpp').read_text(encoding='utf8')
    lookup = re.search(r'const gsp_module \*module_at\(uint32_t pc\)\n\{(.*?)\n\}', cpu, re.S)
    if 'const int gsp_nmodules = 0;' not in stub or not lookup or not re.fullmatch(
        r'\s*int lo = 0, hi = gsp_nmodules - 1;\s*while \(lo <= hi\) \{.*?\n    \}\s*return nullptr;\s*',
        lookup[1], re.S
    ):
        return
    for site in sites:
        if (site['family'] == 'indirect-call' and site['owner'] == 'dispatch' and site['operand'] == 'fn'
            and site['location'].startswith('engine/src/machine/cpu.cpp:')
            and site['expression_line'] == 'if (const auto *m = module_at(pc)) m->fn(c);'):
            site.update(family='excluded-module-call', status='excluded',
                        evidence='wwf_game links the zero-module stub, so module_at returns null')


def bind_return_dispatch(report):
    if not all(u['ast_ok'] for u in report['units']):
        return
    sources = defaultdict(set)
    for site in report['sites']:
        if site['family'] == 'returned-callback':
            sources[site['usr']].add(site['callee_usr'])
    open_providers = {s['usr'] for s in report['sites'] if s['family'] == 'unresolved-callback-return'}
    report['return_dispatch_targets'] = {key: sorted(targets) for key, targets in sources.items()
                                         if key not in open_providers}
    for site in report['sites']:
        if site['family'] == 'return-indirect-call' and site['callee_usr'] in report['return_dispatch_targets']:
            site.update(status='possible', evidence='all returns in the typed callback provider were resolved',
                        target_set=site['callee_usr'])


def indirect_summary(sites):
    call_families = {'indirect-call', 'registry-indirect-call', 'return-indirect-call'}
    patterns = {s['location'] for s in sites if s['family'] == 'template-call-pattern'}
    indexed = {s['location'] for s in sites if s['family'] == 'template-call-pattern' and s['indexed_calls']}
    return dict(
        unknown_call_sites=len({(s['location'], s['usr']) for s in sites
                               if s['status'] == 'unknown' and s['family'] in call_families}),
        template_patterns=len(patterns), template_patterns_with_indexed_calls=len(indexed),
    )


def potential_paths(report, roots, edges):
    indirect = defaultdict(list)
    via = {'registered-callback': {}, 'resolved-indirect-call': {}}
    for site in report['sites']:
        if site['family'] in via:
            indirect[site['usr']].append(site)
        if site.get('target_set') == 'registry_dispatch_targets':
            for target in report['registry_dispatch_targets']:
                indirect[site['usr']].append(dict(site, family='resolved-indirect-call', callee_usr=target))
        if site['family'] == 'return-indirect-call' and 'target_set' in site:
            for target in report['return_dispatch_targets'][site['target_set']]:
                indirect[site['usr']].append(dict(site, family='resolved-indirect-call', callee_usr=target))
        if 'storage_flow' in site:
            for target in report['storage_dispatch_targets'][site['storage_flow']]:
                indirect[site['usr']].append(dict(site, family='resolved-indirect-call', callee_usr=target))
    parents={r:None for r in roots}
    queue=deque(sorted(roots))
    while queue:
        key=queue.popleft()
        for target,_ in sorted(edges.get(key,())):
            if target not in parents: parents[target]=key; queue.append(target)
        for site in indirect[key]:
            target = site['callee_usr']
            if target in parents:
                continue
            parents[target] = key
            via[site['family']][target] = site['location']
            queue.append(target)
    report['potential_call_parents']=parents
    report['potential_registration_edges'] = via['registered-callback']
    report['potential_indirect_edges'] = via['resolved-indirect-call']
    for site in report['sites']:
        if site['usr'] in parents and site['status'] == 'possible':
            site['path_basis'] = 'potential_call_parents; indirect entries marked in potential_registration_edges and potential_indirect_edges'


def indirect(report,obs,asm,build):
    import tempfile
    import source_map
    from indirect_map import write_indirect_map
    from xgen import drone_script_header, drone_tables_header
    from table_routes import (ROUTES, prove_disabled_security_table, prove_slots, tune_cursor_sources,
                              verified_sources, verify_crowd_animation_commands, verify_fighter_animation_commands,
                              verify_particle_animation_commands, verify_release_error_log, verify_variant_linkage)
    rom,kind=source_map.xasm.image(asm)
    if rom!=(build/'xlat/rom.bin').read_bytes(): raise ValueError('assembled source differs from linked build ROM')
    report['tune_cursor_sources'] = tune_cursor_sources(asm)
    verify_variant_linkage(build, report, 'animation_legacy')
    verify_variant_linkage(build, report, 'climb')
    verify_variant_linkage(build, report, 'drone_script')
    drone = (build / 'xlat/drone_scripts.inc').read_text(encoding='utf8')
    if drone != drone_script_header(asm, rom, kind):
        raise ValueError('linked drone command metadata differs from the assembled scripts')
    drone_tables = (build / 'xlat/drone_tables.inc').read_text(encoding='utf8')
    if drone_tables != drone_tables_header(asm, rom, kind):
        raise ValueError('linked drone selection metadata differs from the assembled tables')
    report['drone_script_commands'] = dict(count=drone.count('DroneAction::'), status='confirmed',
                                           evidence='regenerated from linked ROM; separate standalone and reference readers')
    verify_release_error_log(asm, build, report)
    report['fighter_animation_commands'] = verify_fighter_animation_commands(asm, build)
    report['particle_animation_commands'] = verify_particle_animation_commands(asm, build)
    report['crowd_animation_commands'] = verify_crowd_animation_commands(asm, build)
    with tempfile.TemporaryDirectory(dir=build) as temp:
        out=Path(temp)
        source_map.write_map(asm,build,out)
        source_map.write_indexes(out,rom)
        write_indirect_map(asm,build,out,rom)
        with (out/'tables.tsv').open(encoding='utf8') as f:
            slots=list(csv.DictReader(f,delimiter='\t'))
        report['original_table_slots']=len(slots)
        modules = {module.name.lower(): module for module in asm.modules}
        starts = {key: modules[key[0]].label_value(key[1]) for key in ROUTES
                  if key[0] in modules and key[1] in modules[key[0]].labels}
        proofs=prove_slots(slots,verified_sources(report),starts)
        with (out/'transfers.tsv').open(encoding='utf8') as f:
            proofs.update(prove_disabled_security_table(asm, slots, csv.DictReader(f, delimiter='\t')))
        if any(proof['owner_label'] == 'ALARM_TAB' and proof['status'] == 'excluded' for proof in proofs.values()):
            for site in report['sites']:
                if site['location'].startswith('engine/src/game/dirq.cpp:') and site['owner'] == 'clock_update':
                    site.update(status='excluded', evidence='clock_update returns before any RTC access when '
                                'gsp_nmodules is zero in the verified standalone link')
        if any(proof['module'] == 'main' and proof['owner_label'] == 'giiend' for proof in proofs.values()):
            for site in report['sites']:
                if (site['location'].startswith('engine/src/machine/machine.cpp:') and
                        site['owner'] == 'bind_trap_vectors' and site['family'] == 'unclassified-array' and
                        site['operand'] == 'names'):
                    site.update(status='possible', evidence='32 verified compatibility symbol names. '
                                'The loop is bounded by the size of the destination array.')
        report['reviewed_table_slots']=list(proofs.values())
        report['unresolved_table_slots']=[dict(**s,status='unknown',evidence='source table slot without resolved C++ entry')
                                          for s in slots if s['entry_status'] in ('inspect_caller','unknown_target','dynamic')
                                          and s['site'] not in proofs]
        report['table_entry_statuses']=dict(Counter(s['entry_status'] for s in slots))
        rows=list(csv.DictReader((out/'indirect-sites.tsv').read_text(encoding='utf8').splitlines(),delimiter='\t'))
        targets=defaultdict(list)
        for t in csv.DictReader((out/'indirect-targets.tsv').read_text(encoding='utf8').splitlines(),delimiter='\t'):
            targets[t['site']].append([t['declared_value'],t['operand']])
    for row in rows:
        scene=obs['reference'].get(row['site'],[])
        report['original_indirect'].append(dict(**row,status='possible',reference_block_scenarios=scene,
            targets=targets[row['site']],evidence='fresh linked assembly and reviewed target producers; native counterpart unresolved'))
