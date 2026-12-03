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


def slide_cursor_route(report, hits, edges):
    """Follow the cursor callback through the AST down to fixed-width memory I/O."""
    roots = [key for key in edges if '@F@ani_slideatopp#' in key and 'AnimationCursor' in key]
    if len(roots) != 1:
        raise ValueError('cannot identify the cursor entry for animation command 96')
    pending = list(roots)
    visited = set()
    leaves = set()
    while pending:
        caller = pending.pop()
        if caller in visited:
            continue
        visited.add(caller)
        for target, name in edges.get(caller, ()):
            if name in ('gsp_rd', 'gsp_wr') and target.startswith(f'c:gsp.h@F@{name}#'):
                leaves.add(name)
            elif target in edges or name == 'signed_value':
                pending.append(target)
            else:
                raise ValueError(f'unreviewed slide callback edge: {caller} -> {target}')
    sites = [s['location'] for s in report['sites'] if s['usr'] in visited]
    if sites or leaves != {'gsp_rd', 'gsp_wr'}:
        raise ValueError(f'slide callback has unresolved machine dependencies: {sites}, leaves={leaves}')
    report['slide_cursor'] = dict(functions=sorted(visited), memory_boundary=sorted(leaves), hits=hits)


def witnesses(report,obs,edges):
    src='engine/src/game/animation_motion.cpp'
    motion=(ROOT/src).read_text().splitlines()
    anim=(ROOT/'engine/src/game/anim.cpp').read_text()
    # Only the unconditional A4 read before select_opponent is certified here.
    # Other accesses in the function can depend on data, even on a route with hits.
    observed=[]
    for code,cmd,func,increment in [(96,'ani_slideatopp','slide_at_opponent',128),(8,'ani_leapatopp','leap_at_opponent',160)]:
        if code == 96 and 'CMD(96, ani_slideatopp)' in anim:
            try:
                slide_cursor_route(report, obs['commands'].get(cmd, []), edges)
            except ValueError as changed:
                report['gaps'].append(dict(location=src, reason=str(changed)))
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
    # Distinguish a potential (possibly guarded) static call chain from an execution witness.
    roots=set(observed)
    # An entry point need not contain a machine access itself. Keep callers
    # from the full AST graph even if they have no row in the debt inventory.
    roots.update(key for key in edges if re.match(r'^c:@F@(main|SDL_main|WinMain)(?:#|$)', key))
    for site in report['sites']:
        if site['owner'] in ('main','SDL_main','WinMain') and site['usr']: roots.add(site['usr'])
    potential_paths(report, roots, edges)


def potential_paths(report, roots, edges):
    indirect = defaultdict(list)
    via = {'registered-callback': {}, 'resolved-indirect-call': {}}
    for site in report['sites']:
        if site['family'] in via:
            indirect[site['usr']].append(site)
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
    rom,_=source_map.xasm.image(asm)
    if rom!=(build/'xlat/rom.bin').read_bytes(): raise ValueError('assembled source differs from linked build ROM')
    with tempfile.TemporaryDirectory(dir=build) as temp:
        out=Path(temp)
        source_map.write_map(asm,build,out)
        source_map.write_indexes(out,rom)
        write_indirect_map(asm,build,out,rom)
        with (out/'tables.tsv').open(encoding='utf8') as f:
            slots=list(csv.DictReader(f,delimiter='\t'))
        report['original_table_slots']=len(slots)
        report['unresolved_table_slots']=[dict(**s,status='unknown',evidence='source table slot without resolved C++ entry')
                                          for s in slots if s['entry_status'] in ('inspect_caller','unknown_target','dynamic')]
        report['table_entry_statuses']=dict(Counter(s['entry_status'] for s in slots))
        rows=list(csv.DictReader((out/'indirect-sites.tsv').read_text(encoding='utf8').splitlines(),delimiter='\t'))
        targets=defaultdict(list)
        for t in csv.DictReader((out/'indirect-targets.tsv').read_text(encoding='utf8').splitlines(),delimiter='\t'):
            targets[t['site']].append([t['declared_value'],t['operand']])
    for row in rows:
        scene=obs['reference'].get(row['site'],[])
        report['original_indirect'].append(dict(**row,status='possible',reference_block_scenarios=scene,
            targets=targets[row['site']],evidence='fresh linked assembly and reviewed target producers; native counterpart unresolved'))
