"""Fast negative controls + assertions against the actual paired build."""
from build_env import ROOT, run
from moves import classify, group, tables, xmoves
from linked_moves import compare
import shutil
import hashlib


def tests(build, env, report):
    assert classify('SOUND',{'SOUND'}, {'SOUND'})=='game-command'
    assert classify('NEW',{'NEW'},{'NEW'})=='unknown'
    assert classify('LD',{}, {'LD'})=='unknown'
    def pattern(op,addr):
        return group([[op,'7','0','0',addr,'0']])[1]
    assert pattern('JCC','123')==pattern('JCC','456')
    assert pattern('JCC','123')!=pattern('JUMP','123')
    assert pattern('LD','123')!=pattern('LD','456')
    # No game edit. Parse this temporary fixture with the same libclang executable.
    fixture=build/'audit-negative.cpp'
    fixture.write_text('struct gsp { int r[32]; }; struct Image { int r[32]; };\n'
                       'int read(gsp *c, Image *image) { auto &regs=c->r; return regs[15]+image->r[4]; }\n'
                       'const char *text="c->r[SP]"; // stack and Frame and gsp_call(c, address)\n')
    out=run([build/'autonomy-ast.exe', ROOT, shutil.which('clang-cl',path=env['PATH']), '/TP', fixture],
            capture_output=True,text=True,env=env).stdout
    assert out.count('\tstack-register\t15\t')==1 and '\tregister-index\t4\t' not in out
    assert '\tcall\tgsp_call\t' not in out
    programs=tables((build/'xlat/moves.inc').read_text())
    address=next(iter(programs))
    owner,rep,body,offset=programs[address]
    programs[address]=(owner+1,rep,body,offset)
    try:
        compare(build/'wwf_game.exe',(build/'wwf_game.map').read_text(),programs,xmoves.K)
    except ValueError as mismatch:
        assert str(mismatch)=='linked program differs from generated row '+address
    else:
        raise AssertionError('a modified owner passed the binary comparison')
    assert len(report['history_57'])==len({p['address'] for p in report['history_57']})==57
    address_list='\n'.join(sorted(p['address'] for p in report['history_57'])).encode()
    assert hashlib.sha256(address_list).hexdigest()=='ead6b1ec47abe8fd081ad6127e5d0bdd69c1e6ebec8e8618bdffd143be89f219'
    assert all(x['interpreter_debt_before']>0 and x['interpreter_debt_after']==0 for x in report['history_57'])
    if report['game_tree']==run(['git','rev-parse','87f90f0:engine/src'],cwd=ROOT,capture_output=True,text=True).stdout.strip():
        w=next(w for w in report['witnesses'] if w['probe']=='ani_slideatopp')
        assert w['location'].endswith('animation_motion.cpp:146:39')
        assert any(n>0 and not any(report['scenarios'][s]['counters'].values()) for s,n in w['hits'])
        assert any(k.startswith('c:@F@main') and v is None for k,v in report['potential_call_parents'].items())
    return ['typed alias and unrelated member/comment/string', 'decoder and rule boundaries',
            'generated owner mismatch rejected against linked PE', '57 historical address transitions',
            'animation command witness on pinned source']
