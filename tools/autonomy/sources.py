"""Join selected Ninja link edges to PE map and libclang semantic source locations."""
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import ctypes
import json
from pathlib import Path
import re
import shutil
import subprocess

from build_env import ROOT, run


def split_windows(command):
    argc = ctypes.c_int()
    fn = ctypes.windll.shell32.CommandLineToArgvW
    fn.restype = ctypes.POINTER(ctypes.c_wchar_p)
    args = fn(command, ctypes.byref(argc))
    if not args:
        raise OSError('invalid compiler command')
    try:
        return args[:argc.value]
    finally:
        ctypes.windll.kernel32.LocalFree(ctypes.cast(args, ctypes.c_void_p))


def link_inputs(build, env):
    ninja = shutil.which('ninja', path=env['PATH'])
    query = run([ninja, '-C', build, '-t', 'query', 'wwf_game.exe'], capture_output=True, text=True).stdout
    def dependencies(query):
        lines = query.split('  input:')[1].split('  outputs:')[0].splitlines()[1:]
        return [s.strip().removeprefix('| ') for s in lines if s.strip() and not s.strip().startswith('||')]

    inputs = dependencies(query)
    objects = {Path(s).as_posix() for s in inputs if s.endswith('.obj')}
    # Today the player links project .obj files directly. If they move into a local
    # archive, inspect all candidate members conservatively (a map may omit dead code).
    archive_candidates = {}
    for lib in inputs:
        if lib.lower().endswith(('.lib','.a')) and not Path(lib).is_absolute():
            query = run([ninja,'-C',build,'-t','query',lib],capture_output=True,text=True).stdout
            if '  input:' in query:
                for member in dependencies(query):
                    if member.endswith('.obj'):
                        key=Path(member).as_posix()
                        objects.add(key)
                        archive_candidates[key]=lib
    database = json.loads((build/'compile_commands.json').read_text())
    rows = {Path(r['output']).as_posix(): r for r in database}
    selected = [rows[o] for o in sorted(objects & rows.keys())]
    missing = sorted(objects - rows.keys())
    excluded = [dict(location=Path(r['file']).name, object=o, family='compilation-outside-player',
                     status='excluded', evidence='compile database object absent from the wwf_game link edge')
                for o,r in rows.items() if o not in objects]
    ninja_file = (build/'build.ninja').read_text()
    edge = re.search(r'^build wwf_game\.exe:.*?(?=\n\S|\Z)', ninja_file, re.M|re.S)[0]
    libs = re.search(r'^  LINK_LIBRARIES = (.*)$', edge, re.M)
    return selected, excluded, missing, (split_windows(libs[1]) if libs else []), inputs, archive_candidates


def semantic_parser(build, env, executable='autonomy-ast.exe'):
    llvm = Path(shutil.which('clang-cl', path=env['PATH'])).resolve().parents[1]
    helper = build/executable
    source = ROOT/'tools/autonomy/ast.cpp'
    compiler = llvm/'bin/clang++.exe'
    library = llvm/'lib/libclang.lib'
    dependencies = (source, Path(__file__), compiler, library, llvm/'include/clang-c/Index.h')
    if not helper.exists() or any(path.stat().st_mtime_ns > helper.stat().st_mtime_ns for path in dependencies):
        # The scanner walks nested Clang cursors on the main thread. The default
        # Windows linker reserve is too small for the native registration unit.
        run([compiler, '-std=c++17', source, '-I'+str(llvm/'include'), library,
             '-Xlinker', '/STACK:8388608', '-o', helper], env=env)
    def parse(row):
        compiler, *options = split_windows(row['command'])
        cmd = [helper, ROOT, llvm/'bin/clang-cl.exe', *[o for o in options if not o.startswith(('/Fo','/Fd'))]]
        options=dict(cwd=row['directory'],env=env,capture_output=True,text=True,errors='replace')
        proc = subprocess.run(cmd, **options)
        shim = None
        if proc.returncode and 'SDL_endian.h' in proc.stderr and "definition of builtin function '_m_prefetch'" in proc.stderr:
            # SDL 2.30's old Clang-only intrinsic fallback collides with the current builtin.
            shim='/D__PRFCHWINTRIN_H'
            proc=subprocess.run([*cmd,shim], **options)
        return row, proc, shim

    return parse


def analyze(build, env, report, collect_graph=False):
    selected, excluded, missing, libs, inputs, archive_candidates = link_inputs(build, env)
    report['excluded_objects'] = excluded
    map_text = (build/'wwf_game.map').read_text(errors='replace')
    map_objects = set(re.findall(r'^\s*\w+:\w+\s+\S+\s+[\da-fA-F]+\s+(?:[fi]\s+)*(\S+\.obj)\s*$', map_text,re.M))
    report['link'] = dict(inputs=inputs, libraries=libs, map_objects=sorted(map_objects),
                          archive_candidates=archive_candidates, missing_compile_commands=missing)
    gaps = report['gaps']
    for obj in missing:
        gaps.append(dict(location=obj, reason='link object has no compilation database command'))
    for lib in libs:
        gaps.append(dict(location=Path(lib).name, reason='external library internals outside project AST'))
    names = {Path(r['output']).name for r in selected}
    for obj in sorted(map_objects-names):
        if ':' not in obj:
            gaps.append(dict(location=obj, reason='map object without matching project compile command'))
    parse = semantic_parser(build, env)
    unique = {}
    report['units'] = []
    known_tables = {'kSteps','kProgs','kChains','kJEntries','kMovePlaybacks','kMoveSounds','kButtonActions',
                    'kBlockActions','kFighterModeRoutes'}
    generated = set()
    project_files = set()
    callback_sources = defaultdict(set)
    open_callback_sources = defaultdict(set)
    edges = defaultdict(set)
    concrete_calls = defaultdict(set)
    definitions, call_sites = set(), set()
    move_wake_facts = set()
    with ThreadPoolExecutor(max_workers=6) as pool:
        for row,proc,shim in pool.map(parse,selected):
            obj = Path(row['output']).name
            unit = Path(row['file']).relative_to(ROOT).as_posix()
            key=Path(row['output']).as_posix()
            owners=[o for o in map_objects if o==obj or o.lower().endswith(':'+obj.lower())]
            report['units'].append(dict(source=unit, object=key, map_owners=sorted(owners),
                                        compile_command=row['command'], compile_directory=row['directory'],
                                        link_archive=archive_candidates.get(key), ast_ok=proc.returncode==0, clang_shim=shim))
            if proc.returncode:
                gaps.append(dict(location=unit, reason='AST parse error', diagnostics=proc.stderr[:2200]))
                continue
            for line in proc.stdout.splitlines():
                path, ln, col, owner, key, kind, detail, target = line.split('\t')
                if kind == 'function-definition':
                    if collect_graph and key:
                        definitions.add((key, owner, f'{path}:{ln}:{col}'))
                    continue
                if kind in ('move-wake-request', 'move-wake-binding'):
                    if collect_graph and key:
                        sequence, index, storage = detail.split('|', 2)
                        move_wake_facts.add((kind, key, f'{path}:{ln}:{col}', sequence, int(index), storage, target))
                    continue
                if kind=='include':
                    if path.startswith('build/'): generated.add(path)
                    if path.startswith('engine/'): project_files.add(path)
                    continue
                if kind in ('callback-source', 'callback-source-open'):
                    location = f'{path}:{ln}:{col}'
                    if kind == 'callback-source':
                        callback_sources[detail].add((location, target))
                    else:
                        open_callback_sources[detail].add(location)
                    continue
                family = kind
                if kind == 'concrete-template-call':
                    concrete_calls[f'{path}:{ln}:{col}'].add((key,target))
                    continue
                if kind=='call':
                    if target: edges[key].add((target,detail))
                    if collect_graph and key and target:
                        call_sites.add((key, owner, target, detail, f'{path}:{ln}:{col}'))
                    if detail in ('call','jump') and '@N@game@F@' in target:
                        family='compatibility-call-or-jump'
                    elif detail in ('gsp_call','gsp_run','gsp_run_until','gsp_trap','gsp_service_interrupt'):
                        family='dispatch-or-fallback'
                    elif detail in ('save_register','restore_register','gsp_push','gsp_pop','push_word','pop_word',
                                    'Frame','call_cpp'):
                        family='stack-convention'
                    # The entry registry has two spellings: the machine's C API and the game's own table
                    # (game/native_entries.h). Both are registry sites in the map.
                    elif detail.startswith('gsp_native_') or detail in (
                            'register_native', 'register_native_entry', 'find_native', 'find_native_entry',
                            'clear_natives', 'native_list'):
                        family='callback-registry'
                    elif detail in ('sleep','transfer_process','create_process'):
                        family='process-continuation'
                    else: continue
                if kind=='array-table':
                    if detail in known_tables and path.endswith('/moves.inc'): continue
                    if detail=='fighter_commands' and path.endswith('/xlat/fighter_animation.inc'): continue
                    if detail in ('particle_commands','particle_callbacks') and path.endswith('/xlat/particle_animation.inc'): continue
                    if detail in ('crowd_commands','crowd_returns') and path.endswith('/xlat/crowd_animation.inc'): continue
                    if detail=='kDroneSteps' and path.endswith('/xlat/drone_scripts.inc'): continue
                    if detail.startswith('kDrone') and path.endswith('/xlat/drone_tables.inc'): continue
                    if detail=='commands' and path=='engine/src/game/particle_animation.cpp': continue
                    family='unclassified-array'
                source = f'{path}:{ln}:{col}'
                site = (source,key,family,detail,target)
                if site in unique: continue
                status = 'unknown' if family in ('other-gsp-member','unclassified-array','indirect-call','registry-indirect-call',
                                                'unresolved-registration','return-indirect-call',
                                                'unresolved-callback-return') else 'possible'
                unique[site] = dict(location=source, owner=owner, usr=key, family=family, operand=detail,
                                    status=status, evidence=f'typed AST in selected object {obj}; path to this site unresolved')
                if family in ('compatibility-call-or-jump','dispatch-or-fallback','indirect-call','resolved-indirect-call',
                              'registry-indirect-call',
                              'return-indirect-call','returned-callback','unresolved-callback-return',
                              'template-call-pattern',
                              'registered-callback','forwarded-registration','unresolved-registration'):
                    unique[site]['callee_usr']=target
                if family == 'registered-callback':
                    unique[site]['evidence'] = 'typed function pointer passed to native registration'
                if family == 'resolved-indirect-call':
                    unique[site]['evidence'] = 'candidate inferred from the typed callee expression and its initializer'
                if family == 'unresolved-registration':
                    unique[site]['evidence'] = 'native registration target needs additional data-flow analysis'
                if family == 'forwarded-registration':
                    unique[site]['evidence'] = 'callback argument forwarded unchanged from the registry wrapper'
    report['generated_includes']=sorted(generated)
    report['linked_project_files']=sorted(project_files | {u['source'] for u in report['units']})
    report['callback_sources']={group: sorted(rows) for group,rows in callback_sources.items()}
    report['open_callback_sources']={group: sorted(rows) for group,rows in open_callback_sources.items()}
    for p in sorted(generated):
        if not p.endswith(('/moves.inc','/eq.h','/xlat/fighter_animation.inc','/xlat/particle_animation.inc',
                           '/xlat/crowd_animation.inc','/xlat/error_log.inc','/xlat/drone_scripts.inc',
                           '/xlat/drone_tables.inc')):
            gaps.append(dict(location=p,reason='generated include; table semantics require classification'))
    report['sites']=list(unique.values())
    for s in report['sites']:
        if s['family'] == 'template-call-pattern':
            s['status'] = 'excluded'
            s['evidence'] = 'dependent call in a template pattern; run-time calls belong to instantiated functions'
            s['indexed_calls'] = sorted(concrete_calls.get(s['location'], ()))
            if not s['indexed_calls']:
                gaps.append(dict(location=s['location'], reason='libclang did not map the dependent call to a concrete call'))
    snippets={}
    for s in report['sites']:
        if 'callee_usr' in s:
            path,line,_=s['location'].rsplit(':',2)
            if path not in snippets:
                snippets[path]=(ROOT/path).read_text(encoding='utf8',errors='replace').splitlines()
            s['expression_line']=snippets[path][int(line)-1].strip()
    report['compatibility_transfers']=[s['location'] for s in report['sites'] if s['family']=='compatibility-call-or-jump']
    # Reviewed branches. Keep a newly introduced/changed compatibility transfer
    # in the inventory even if it has no reviewed guard.
    guards={('call_move_routine','return call(c, address);'):'target absent from direct routine bindings, chains and programs',
            ('run_move','return jump(c, addr);'):'address absent from chains and programs'}
    report['fallbacks']=[]
    for s in report['sites']:
        if s['family']=='compatibility-call-or-jump':
            guard=guards.get((s['owner'],s['expression_line'].partition('//')[0].strip()))
            if guard:
                report['fallbacks'].append(dict(location=s['location'],guard=guard,status='possible',
                                                 evidence=s['expression_line']))
    if collect_graph:
        report['call_graph_sources'] = (sorted(definitions), sorted(call_sites))
        report['move_wake_facts'] = sorted(move_wake_facts)
    return edges
