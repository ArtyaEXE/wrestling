"""Fast negative controls + assertions against the actual paired build."""
from build_env import ROOT, run
from moves import classify, group, tables, xmoves
from linked_moves import compare
from evidence import potential_paths
import shutil
import hashlib


def check_ast(build, env):
    fixture=build/'audit-negative.cpp'
    fixture.write_text("""\
struct gsp { int r[32]; }; struct Image { int r[32]; };
int read(gsp *c, Image *image) { auto &regs=c->r; return regs[15]+image->r[4]; }
const char *text="c->r[SP]"; // gsp_call(c, address)
using Callback = int (*)(gsp *);
int first(gsp *); int second(gsp *);
extern "C" int gsp_native_register_entry(unsigned, Callback, const char *);
extern "C" int gsp_native_register(unsigned, int, Callback, const char *);
namespace other { int gsp_native_register_entry(unsigned, Callback, const char *); }
void install(bool choose, Callback incoming) {
    gsp_native_register_entry(0, first, "direct");
    Callback const fixed = choose ? &first : second;
    gsp_native_register(1, 1, fixed, "both");
    Callback mutable_slot = first;
    gsp_native_register_entry(2, mutable_slot, "mutable");
    gsp_native_register_entry(3, choose ? first : incoming, "unknown branch");
    other::gsp_native_register_entry(4, second, "unrelated");
}
#include <utility>
void install_table(unsigned i, Callback incoming) {
    Callback const handlers[] = {first, second};
    gsp_native_register_entry(0, handlers[1], "index");
    gsp_native_register_entry(1, handlers[i], "all indexes");
    Callback editable[] = {first, second};
    gsp_native_register_entry(2, editable[i], "mutable array");
    struct Hook { unsigned address; Callback fn; };
    const Hook hooks[] = {{0, first}, {1, incoming}};
    for (const auto &hook : hooks)
        gsp_native_register_entry(hook.address, hook.fn, "one known field");
    const std::pair<unsigned, Callback> entries[] = {{0, second}, {1, first}};
    for (const auto &[address, callback] : entries)
        gsp_native_register_entry(address, callback, "pair");
    struct Live { mutable Callback fn; };
    const Live live[] = {{first}};
    for (const auto &item : live)
        gsp_native_register_entry(3, item.fn, "mutable member");
    for (const auto &item : {first, second})
        gsp_native_register_entry(4, item, "non-array range");
}
int install_lambdas(unsigned i, gsp *cpu) {
    gsp_native_register_entry(1, [](gsp *c) { return c->r[7]; }, "inline");
    Callback const fixed = +[](gsp *c) { return c->r[8]; };
    gsp_native_register_entry(2, fixed, "const pointer");
    Callback const table[] = {
        [](gsp *c) { return c->r[9]; },
        static_cast<Callback>([](gsp *c) { return c->r[10]; }),
    };
    gsp_native_register_entry(3, table[i], "table");
    auto local = [](gsp *c) { return c->r[11]; };
    gsp_native_register_entry(4, [](auto *c) { return c->r[12]; }, "generic");
    return local(cpu);
}
template<int Slot> int slot_read(gsp *c) { return c->r[Slot]; }
template<> int slot_read<5>(gsp *c) { return c->r[19]; }
template<int Slot> int wrapper(gsp *c) { return slot_read<Slot>(c); }
template<class T> int overloaded(gsp *c) { return c->r[20]; }
template<class T> int overloaded(int) { return 0; }
void install_templates(unsigned i) {
    Callback const table[] = {slot_read<2>, slot_read<3>, slot_read<5>, overloaded<int>};
    gsp_native_register_entry(0, table[i], "some concrete instances");
    gsp_native_register_entry(1, wrapper<4>, "direct instance");
}
""", encoding='utf8')
    out=run([build/'autonomy-ast.exe', ROOT, shutil.which('clang-cl',path=env['PATH']), '/std:c++17', '/TP', fixture],
            capture_output=True,text=True,env=env).stdout
    assert '\tcall\tgsp_call\t' not in out
    rows = [line.split('\t') for line in out.splitlines()]
    assert [(row[5], row[6]) for row in rows if row[3] == 'read' and row[5].endswith('-register')] == [
        ('stack-register', '15')]
    assert not any(row[3] == 'read' and row[5] == 'register-index' for row in rows)
    callbacks = [(row[1], row[6]) for row in rows if row[5] == 'registered-callback' and
                 row[3] in ('install', 'install_table')]
    assert callbacks == [('10', 'first'), ('12', 'first'), ('12', 'second'),
                         ('21', 'second'), ('22', 'first'), ('22', 'second'), ('28', 'first'),
                         ('31', 'first'), ('31', 'second')], callbacks
    unresolved = [row[1] for row in rows if row[5] == 'unresolved-registration']
    assert unresolved == ['14', '15', '24', '28', '35', '37', '49', '59'], unresolved
    # Each registered closure owns its own register access. The ordinary local
    # lambda still has a direct edge to the same operator() that owns its body.
    lambdas = [row for row in rows if row[5] == 'registered-callback' and row[6] == 'lambda']
    lambda_keys = {row[7] for row in lambdas}
    assert len(lambdas) == len(lambda_keys) == 4
    reads = [(row[4], row[6]) for row in rows if row[5] == 'register-index']
    assert sorted(reg for key, reg in reads if key in lambda_keys) == ['10', '7', '8', '9']
    local, = [row for row in rows if row[5:7] == ['call', 'operator()'] and row[3] == 'install_lambdas']
    assert not any(key == local[4] and reg in ('7', '8', '9', '10', '11') for key, reg in reads)
    assert (local[7], '11') in reads
    template_targets = [row for row in rows if row[3] == 'install_templates' and row[5] == 'registered-callback']
    table_keys = {row[7] for row in template_targets if row[1] == '59'}
    assert len(table_keys) == 3, template_targets
    assert {reg for key, reg in reads if key in table_keys} == {'2', '3', '19'}
    wrapper, = [row for row in template_targets if row[6] == 'wrapper']
    wrapped_read, = [row for row in rows if row[4] == wrapper[7] and row[5:7] == ['call','slot_read']]
    assert (wrapped_read[7], '4') in reads


def check_registration_paths():
    report = {'sites': [
        dict(family='registered-callback', usr='install', callee_usr='callback', location='test.cpp:8',
             status='possible'),
        dict(family='unresolved-registration', usr='install', callee_usr='', location='test.cpp:9',
             status='unknown'),
        dict(family='registered-callback', usr='unused_installer', callee_usr='unused', location='test.cpp:12',
             status='possible'),
    ]}
    potential_paths(report, {'main'}, {'main': {('install', 'install')}, 'callback': {('leaf', 'leaf')}})
    assert report['potential_registration_edges'] == {'callback': 'test.cpp:8'}
    assert report['potential_call_parents'] == {'main': None, 'install': 'main',
                                               'callback': 'install', 'leaf': 'callback'}
    assert report['sites'][1]['status'] == 'unknown'


def tests(build, env, report):
    assert classify('SOUND',{'SOUND'}, {'SOUND'})=='game-command'
    assert classify('NEW',{'NEW'},{'NEW'})=='unknown'
    assert classify('LD',{}, {'LD'})=='unknown'
    def pattern(op,addr):
        return group([[op,'7','0','0',addr,'0']])[1]
    assert pattern('JCC','123')==pattern('JCC','456')
    assert pattern('JCC','123')!=pattern('JUMP','123')
    assert pattern('LD','123')!=pattern('LD','456')
    check_ast(build, env)
    check_registration_paths()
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
    return ['typed alias and unrelated member/comment/string', 'native registration targets and potential paths',
            'decoder and rule boundaries',
            'generated owner mismatch rejected against linked PE', '57 historical address transitions',
            'animation command witness on pinned source']
