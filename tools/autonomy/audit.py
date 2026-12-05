"""From the arcade checkout: python tools/autonomy/audit.py (MSVC 2022, LLVM with libclang, local game assets)."""
import argparse
import gzip
import json
import shutil
from pathlib import Path
import sys
import tempfile

from build_env import ROOT, build, environment, run
from call_graph import call_graph
import evidence
from flows import bind_storage_flows
import moves
import plan
import remaining
import sources
from test_audit import tests
sys.path.insert(0,str(ROOT/'tools'))
from player_linkage import link_map


def git(*args):
    return run(['git',*args],cwd=ROOT,capture_output=True,text=True).stdout.strip()


def audit(folder, out, check_only=False, count_remaining=False, static_only=False, graph_path=None):
    env=environment()
    folder.mkdir(parents=True,exist_ok=True)
    report=dict(schema=1,revision=git('rev-parse','HEAD'),game_tree=git('rev-parse','HEAD:engine/src'),
                analysis_files_modified=git('status','--porcelain','--','engine/src','tools/xlat').splitlines(),
                scope='wwf_game Release MSVC; original modules and cabinet-only routes are not player roots',
                statuses={'confirmed':'link composition or witnessed site, evidence identifies which',
                          'possible':'statically present with potential reachability',
                          'excluded':'object or code excluded by the recorded evidence',
                          'unknown':'missing parse, target or classification'},
                gaps=[],scenarios={},moves=[],witnesses=[],original_indirect=[],runtime_evidence=not static_only)
    if static_only:
        build(folder, None, env)
        obs = dict(reference={}, player={}, commands={})
    else:
        with tempfile.TemporaryDirectory(prefix='route-evidence-',dir=folder) as tmp:
            build(folder,Path(tmp),env)
            obs=evidence.scenarios(Path(tmp),report)
    game,archive,cpu,step_table=link_map(folder,'wwf_game')
    ref,ref_archive,ref_cpu,_=link_map(folder,'wwf_engine')
    report['binary_cpu']=[dict(symbol=s,status='confirmed',location='wwf_game.map',evidence='linked symbol in matched PE map')
                          for s in sorted(cpu)]
    report['binaries']={exe:evidence.digest(folder/(exe+'.exe')) for exe in ('wwf_engine','wwf_game')}
    report['input_sha256']={p:evidence.digest(folder/p) for p in ('compile_commands.json','build.ninja',
                            'wwf_game.map','wwf_engine.map','xlat/moves.inc','xlat/fighter_animation.inc',
                            'xlat/particle_animation.inc','xlat/crowd_animation.inc','xlat/error_log.inc',
                            'xlat/drone_scripts.inc','xlat/drone_tables.inc','xlat/rom.bin')}
    report['clang']=run([shutil.which('clang-cl',path=env['PATH']),'--version'],capture_output=True,text=True).stdout.splitlines()[0]
    report['link_checks']=dict(game_modules=len(game),game_archive=archive,reference_modules=len(ref),
                               reference_archive=ref_archive,reference_cpu=len(ref_cpu),move_steps_linked=step_table)
    edges=sources.analyze(folder,env,report,collect_graph=graph_path is not None)
    evidence.bind_registry_dispatch(report)
    evidence.bind_return_dispatch(report)
    bind_storage_flows(report)
    report['cpp_indirect_summary']=evidence.indirect_summary(report['sites'])
    evidence.witnesses(report,obs,edges)
    asm=moves.analyze(folder,report,obs)
    evidence.indirect(report,obs,asm,folder)
    print(f"Fighter animation commands: {report['fighter_animation_commands']['count']} assembled entries, "
          "guest dispatch linked only in wwf_engine.")
    particle_commands = report['particle_animation_commands']
    print(f"Particle animation commands: {particle_commands['count']} assembled entries and "
          f"{particle_commands['callback_targets']} ASP_CODE targets linked in the standalone decoder.")
    crowd_commands = report['crowd_animation_commands']
    print(f"Crowd animation commands: {crowd_commands['count']} assembled entries and "
          f"{len(crowd_commands['callback_operands'])} CANI_CODE operands linked in the standalone decoder. "
          f"{len(crowd_commands['continuations'])} original returns have typed continuations.")
    tune_sources = report['tune_cursor_sources']
    print(f"Tune cursor references: {len(tune_sources['reads'])} potentially overlapping absolute reads, "
          f"{len(tune_sources['absolute_writes'])} potentially overlapping absolute writes, "
          f"{len(tune_sources['offset_writes'])} named offset writes.")
    if not step_table and any(m['steps'] for m in report['moves']):
        report['gaps'].append(dict(location='wwf_game.map',reason='generated steps present but linker symbol not identified'))
    report['gaps'].extend(dict(location=p,reason=r) for p,r in [
        ('C++ indirect targets','unknown typed call sites and dependent pattern mapping gaps are tracked separately'),
        ('original indirect transfers','rebuilt original target sets; original block visits do not prove native sites'),
        ('runtime coverage', 'static audit skipped the paired gameplay routes' if static_only else
         '28 matched cold starts; loading snapshots and unvisited state/input combinations require independent roots'),
        ('external data','runtime ROM/script operands and save data can supply addresses outside statically typed C++ tables')])
    for g in report['gaps']: g['status']='unknown'
    for rule,pattern in list(report['move_rules'].items()):
        ms=[m for m in report['moves'] if m['rule']==rule]
        report['move_rules'][rule]=dict(pattern=pattern,addresses=[m['address'] for m in ms],
            processor_steps=sum(m['processor_steps'] for m in ms),
            reference_scenarios=sorted({s for m in ms for s in m['reference_scenarios']}),
            native_entry_scenarios=sorted({s for m in ms for s in m['player_entries']}))
    report['tests']=tests(folder,env,report)
    if count_remaining:
        print(json.dumps(remaining.summary(remaining.count(report)), indent=2))
    if static_only:
        print('Static audit checked the linked build without running the paired gameplay routes.')
    if graph_path is not None:
        graph = call_graph(report)
        del report['call_graph_sources']
        del report['move_wake_facts']
        graph_path.parent.mkdir(parents=True, exist_ok=True)
        payload = json.dumps(graph, ensure_ascii=False, separators=(',', ':')).encode('utf8')
        tmp = graph_path.with_suffix(graph_path.suffix + '.tmp')
        tmp.write_bytes(gzip.compress(payload, mtime=0))
        tmp.replace(graph_path)
        print(f'Call graph: {graph_path}')
    if check_only:
        counts=report['cpp_indirect_summary']
        print(f"C++ indirect calls: {counts['unknown_call_sites']} unresolved sites, "
              f"{counts['template_patterns_with_indexed_calls']} of {counts['template_patterns']} "
              "dependent patterns mapped to concrete calls.")
        print('Audit and controls passed.')
        return
    out.mkdir(parents=True,exist_ok=True)
    payload=json.dumps(report,ensure_ascii=False,separators=(',',':')).encode('utf8')
    # Keep only complete reports after a successful run.
    for name,data in [('inventory.json.gz',gzip.compress(payload,mtime=0)),('PLAN.md',plan.render(report).encode('utf8'))]:
        tmp=out/(name+'.tmp')
        tmp.write_bytes(data)
        tmp.replace(out/name)
    print(f'Audit and controls passed. {out / "inventory.json.gz"} and {out / "PLAN.md"}')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',type=Path,default=ROOT/'build/autonomy')
    parser.add_argument('--out',type=Path,default=ROOT/'build/autonomy-report')
    parser.add_argument('--check-only', action='store_true', help='validate without writing report files')
    parser.add_argument('--remaining', action='store_true', help='print a count of the remaining acceptance items')
    parser.add_argument('--static-only', action='store_true', help='check the linked build and proofs without replaying the paired routes')
    parser.add_argument('--call-graph', type=Path, help='save source calls, continuations and open links as compressed JSON')
    args=parser.parse_args()
    audit(args.build.resolve(),args.out.resolve(),args.check_only,args.remaining,args.static_only,args.call_graph)
