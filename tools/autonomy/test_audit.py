"""Fast negative controls + assertions against the actual paired build."""
from build_env import ROOT, run
from call_graph import call_graph, tree
from moves import classify, group, tables, xmoves
from linked_moves import compare
from evidence import bind_return_dispatch, indirect_summary, potential_paths
from flows import Flow, code_lines, flow_signature, prove_storage_flows
from table_routes import Route, prove_disabled_security_table, prove_slots
from dataclasses import replace
from types import SimpleNamespace
import shutil
import hashlib
import re


def check_ast(build, env):
    fixture=build/'audit-negative.cpp'
    fixture.write_text("""\
struct gsp { int r[32]; }; struct Image { int r[32]; };
int read(gsp *c, Image *image) { auto &regs=c->r; return regs[15]+image->r[4]; }
const char *text="c->r[SP]"; // gsp_call(c, address)
using Callback = int (*)(gsp *);
int first(gsp *); int second(gsp *); void replace(Callback &);
extern "C" int gsp_native_register_entry(unsigned, Callback, const char *);
extern "C" int gsp_native_register(unsigned, int, Callback, const char *);
namespace other { int gsp_native_register_entry(unsigned, Callback, const char *); }
void install(bool choose, Callback incoming) {
    gsp_native_register_entry(0, first, "direct");
    Callback const fixed = choose ? &first : second;
    gsp_native_register(1, 1, fixed, "both");
    Callback mutable_slot = first; replace(mutable_slot);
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
#include <tuple>
void install_bindings(unsigned i) {
    const std::pair<unsigned, Callback> pairs[] = {{0, first}, {1, second}};
    for (auto [address, callback] : pairs)
        gsp_native_register_entry(address, callback, "read-only copy");
    for (auto [address, callback] : pairs) {
        callback = second;
        gsp_native_register_entry(address, callback, "modified copy");
    }
    struct Hook { unsigned address; Callback fn; const char *name; };
    const Hook hooks[] = {{0, first, "one"}, {1, second, "two"}};
    for (const auto &[address, fn, name] : hooks)
        gsp_native_register_entry(address, fn, name);
    const auto &hook = hooks[i];
    gsp_native_register_entry(hook.address, hook.fn, hook.name);
    gsp_native_register_entry(0, hooks[1].fn, "fixed index");
    const std::tuple<unsigned, Callback, const char *> tuples[] = {{0, second, "tuple"}};
    for (const auto &[address, fn, name] : tuples)
        gsp_native_register_entry(address, fn, name);
}
int five(gsp *c) { return c->r[5]; }
int six(gsp *c) { return c->r[6]; }
template<Callback F> int by_callback(gsp *c) { return F(c); }
void install_callback_templates(unsigned i) {
    const Callback table[] = {by_callback<five>, by_callback<&six>};
    gsp_native_register_entry(0, table[i], "function template arguments");
}
void install_list() {
    for (const auto &[addr, fn] : {std::pair{0u, &first}, std::pair{1u, &second}})
        gsp_native_register_entry(addr, fn, "deduced list");
    for (const auto &[addr, fn] : std::initializer_list<std::pair<unsigned, Callback>>{{2u, first}})
        gsp_native_register_entry(addr, fn, "explicit list");
}
template<bool Enabled> int enabled(gsp *c) { return c->r[Enabled ? 5 : 6]; }
template<bool Enabled, Callback F> int choose(gsp *c) { return Enabled ? F(c) : 0; }
void install_nested(unsigned i) {
    const Callback rows[] = {choose<true, enabled<false>>, choose<false, enabled<true>>};
    gsp_native_register_entry(0, rows[i], "nested and mixed arguments");
}
struct Optional { unsigned address; Callback fn; mutable unsigned resolved; };
template<Callback F> constexpr Optional make_slot(unsigned address) { return {address, F, 0}; }
constexpr Optional built = make_slot<&first>(3);
void install_fields(unsigned i) {
    const Optional entries[] = {{0}, {1, nullptr}, make_slot<second>(2)};
    const auto &entry = entries[i];
    entry.resolved = 1;
    gsp_native_register_entry(entry.address, entry.fn, "optional slot");
    const std::tuple<unsigned, Optional> wrapped[] = {{3, built}};
    for (const auto &[address, child] : wrapped)
        gsp_native_register_entry(address, child.fn, "nested record");
}
template<unsigned Address> int high(gsp *c) { return c->r[Address & 31u]; }
void install_unsigned(unsigned i) {
    const Callback entries[] = {high<0xff000001u>, high<0xff000002u>};
    gsp_native_register_entry(0, entries[i], "unsigned template arguments");
}
int gsp_native_register_entry(unsigned addr, Callback fn, const char *name) {
    return gsp_native_register(addr, 1, fn, name);
}
struct Base { virtual int run(gsp *); };
int indirect(gsp *c, Base &base, unsigned i, Callback incoming) {
    Callback const fixed = i ? first : second;
    Callback read_once = &first;
    const Callback table[] = {first, incoming};
    Callback changed = first;
    if (i) changed = second;
    Callback escaped = first;
    replace(escaped);
    Callback captured = first;
    Callback &alias = (captured = second);
    replace(alias);
    return fixed(c) + read_once(c) + table[i](c) + changed(c) + escaped(c) + captured(c) + base.run(c);
}
template<Callback F> int invoke_non_registry(gsp *c) { return F(c); }
int use_non_registry(gsp *c) { return invoke_non_registry<second>(c); }
static int internal_call(gsp *c, Callback fn) { return fn(c); }
static int escaped_call(gsp *c, Callback fn) { return fn(c); }
auto indirect_entry = &escaped_call;
int use_local(gsp *c) { return internal_call(c, first) + internal_call(c, second); }
int use_escape(gsp *c) { return escaped_call(c, first); }
Callback return_fixed(bool choose) {
    if (choose) return first;
    return second;
}
Callback return_partial(bool choose, Callback incoming) {
    if (choose) return first;
    return incoming;
}
int use_returned(gsp *c, bool choose) {
    const auto fn = return_fixed(choose);
    return fn(c);
}
void invoke_range(gsp *c) {
    for (auto fn : {first, second}) fn(c);
    for (auto fn : {first, second}) {
        replace(fn);
        fn(c);
    }
}
template<class Handler> struct Holder {
    static int run(Handler handler, gsp *c) { return handler.execute(c); }
    template<unsigned N> static int callback(gsp *c) { return c->r[N]; }
    static void install(unsigned i) {
        const Callback entries[] = {callback<2>, callback<3>};
        gsp_native_register_entry(i, entries[i], "static member callbacks");
    }
};
struct Action { int execute(gsp *c) const { return c->r[12]; } };
int use_holder(gsp *c) { return Holder<Action>::run(Action{}, c); }
void install_holder(unsigned i) { Holder<Action>::install(i); }
namespace wwf::game {
struct Entry { unsigned address; Callback fn; };
int register_native(unsigned, int, Callback, const char *);
int register_native_entry(unsigned, Callback, const char *);
Entry *find_native(unsigned);
int register_native_entry(unsigned addr, Callback fn, const char *name) {
    return register_native(addr, 1, fn, name);
}
}
void install_game_api(unsigned i) {
    wwf::game::register_native_entry(0, first, "game direct");
    Callback const table[] = {first, second};
    wwf::game::register_native_entry(1, table[i], "game index");
    wwf::game::register_native_entry(2, [](gsp *c) { return c->r[14]; }, "game lambda");
    wwf::game::register_native(3, 1, second, "game timed");
}
int known_entry(gsp *c) { return c->r[21]; }
void install_known_game_entry() {
    wwf::game::register_native_entry(0x1234, known_entry, "known entry");
}
int gsp_native_register(unsigned addr, int max_insns, Callback fn, const char *name) {
    return wwf::game::register_native(addr, max_insns, fn, name);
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
                 row[3] in ('install', 'install_table') and '@S@Holder' not in row[4]]
    assert callbacks == [('10', 'first'), ('12', 'first'), ('12', 'second'),
                         ('21', 'second'), ('22', 'first'), ('22', 'second'), ('28', 'first'),
                         ('31', 'first'), ('31', 'second'), ('37', 'first'), ('37', 'second')], callbacks
    unresolved = [row[1] for row in rows if row[5] == 'unresolved-registration']
    assert unresolved == ['14', '15', '24', '28', '35', '49', '59', '69'], unresolved
    # Each registered closure owns its own register access. The ordinary local
    # lambda still has a direct edge to the same operator() that owns its body.
    lambdas = [row for row in rows if row[5] == 'registered-callback' and row[6] == 'lambda' and row[3] == 'install_lambdas']
    lambda_keys = {row[7] for row in lambdas}
    assert len(lambdas) == len(lambda_keys) == 4
    range_calls = [(row[5], row[6]) for row in rows if row[3] == 'invoke_range' and 'indirect-call' in row[5]]
    assert range_calls == [('resolved-indirect-call', 'first'), ('resolved-indirect-call', 'second'),
                           ('indirect-call', 'fn')], range_calls
    assert any(row[3] == 'run' and row[5:7] == ['concrete-template-call', 'execute'] for row in rows)
    member_callbacks = {row[7] for row in rows if row[3] == 'install' and
                        row[5:7] == ['registered-callback', 'callback']}
    assert len(member_callbacks) == 2
    reads = [(row[4], row[6]) for row in rows if row[5] == 'register-index']
    assert {reg for key, reg in reads if key in member_callbacks} == {'2', '3'}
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
    bindings = [(row[1], row[6]) for row in rows if row[3] == 'install_bindings' and row[5] == 'registered-callback']
    assert bindings == [('66', 'first'), ('66', 'second'), ('74', 'first'), ('74', 'second'),
                        ('76', 'first'), ('76', 'second'), ('77', 'second'), ('80', 'second')], bindings
    callback_templates = {row[7] for row in rows if row[3] == 'install_callback_templates' and
                          row[5] == 'registered-callback'}
    assert len(callback_templates) == 2
    calls = {row[6] for row in rows if row[4] in callback_templates and row[5] == 'call'}
    assert calls == {'five', 'six'}, calls
    lists = [(row[1], row[6]) for row in rows if row[3] == 'install_list' and row[5] == 'registered-callback']
    assert lists == [('91', 'first'), ('91', 'second'), ('93', 'first')], lists
    nested = [row for row in rows if row[3] == 'install_nested' and row[5] == 'registered-callback']
    assert len({row[7] for row in nested}) == 2, nested
    fields = [row[6] for row in rows if row[3] == 'install_fields' and row[5] == 'registered-callback']
    assert fields == ['second', 'first'], fields
    high = {row[7] for row in rows if row[3] == 'install_unsigned' and row[5] == 'registered-callback'}
    assert len(high) == 2 and {reg for key, reg in reads if key in high} == {'1','2'}
    forwarded = [(row[3], row[6]) for row in rows if row[5] == 'forwarded-registration']
    # The wrapper chain forwards the callback parameter: the machine's entry wrapper into its timed wrapper, the timed
    # wrapper into the game's timed registration and the game's entry wrapper into the same timed registration.
    assert forwarded == [('gsp_native_register_entry', 'gsp_native_register'),
                         ('register_native_entry', 'register_native'),
                         ('gsp_native_register', 'register_native')], forwarded
    # The game's table API registers the same callbacks as the machine's C API.
    game_callbacks = [(row[1], row[6]) for row in rows
                      if row[3] == 'install_game_api' and row[5] == 'registered-callback']
    assert sorted(name for _, name in game_callbacks) == ['first', 'first', 'lambda', 'second', 'second'], game_callbacks
    assert len({row[7] for row in rows if row[3] == 'install_game_api' and row[5] == 'registered-callback'
                and row[6] == 'lambda'}) == 1
    known, = [row for row in rows if row[3] == 'install_known_game_entry' and row[5] == 'registered-callback']
    assert known[6] == 'known_entry', known
    indirect_rows = [row for row in rows if row[3] == 'indirect' and row[5] in ('resolved-indirect-call', 'indirect-call')]
    by_column = {}
    for row in indirect_rows:
        by_column.setdefault(row[2], []).append((row[5], row[6]))
    assert list(by_column.values()) == [
        [('resolved-indirect-call', 'first'), ('resolved-indirect-call', 'second')],
        [('resolved-indirect-call', 'first')],
        [('resolved-indirect-call', 'first'), ('indirect-call', '')],
        [('resolved-indirect-call', 'first'), ('resolved-indirect-call', 'second')],
        [('indirect-call', 'escaped')],
        [('indirect-call', 'captured')],
        [('indirect-call', 'run')],
    ], indirect_rows
    pattern, = [row for row in rows if row[3] == 'invoke_non_registry' and row[5] == 'template-call-pattern']
    concrete, = [row for row in rows if row[3] == 'invoke_non_registry' and row[5] == 'concrete-template-call']
    assert concrete[1:3] == pattern[1:3] and concrete[4] != pattern[4]
    assert concrete[6] == 'second'
    internal_calls = [row[6] for row in rows if row[3] == 'internal_call' and row[5] == 'resolved-indirect-call']
    assert internal_calls == ['first','second']
    assert any(row[3] == 'escaped_call' and row[5] == 'indirect-call' for row in rows)
    returned = {row[6] for row in rows if row[3]=='return_fixed' and row[5]=='returned-callback'}
    assert returned == {'first', 'second'}
    assert any(row[3]=='return_partial' and row[5]=='unresolved-callback-return' for row in rows)
    from_return, = [row for row in rows if row[3]=='use_returned' and row[5]=='return-indirect-call']
    assert any(row[4]==from_return[7] and row[3]=='return_fixed' for row in rows)


def check_registration_paths():
    report = {'sites': [
        dict(family='registered-callback', usr='install', callee_usr='callback', location='test.cpp:8',
             status='possible'),
        dict(family='unresolved-registration', usr='install', callee_usr='', location='test.cpp:9',
             status='unknown'),
        dict(family='registered-callback', usr='unused_installer', callee_usr='unused', location='test.cpp:12',
             status='possible'),
        dict(family='resolved-indirect-call', usr='leaf', callee_usr='effect', location='test.cpp:15',
             status='possible'),
    ]}
    potential_paths(report, {'main'}, {'main': {('install', 'install')}, 'callback': {('leaf', 'leaf')}})
    assert report['potential_registration_edges'] == {'callback': 'test.cpp:8'}
    assert report['potential_indirect_edges'] == {'effect': 'test.cpp:15'}
    assert report['potential_call_parents'] == {'main': None, 'install': 'main',
                                               'callback': 'install', 'leaf': 'callback', 'effect': 'leaf'}
    assert report['sites'][1]['status'] == 'unknown'


def check_call_graph():
    defs = [('left', 'left', 'test.cpp:1:1'), ('right', 'right', 'test.cpp:5:1'),
            ('shared', 'shared', 'test.cpp:9:1'), ('wake', 'wake', 'test.cpp:20:1')]
    calls = [('left', 'left', 'shared', 'shared', 'test.cpp:2:3'),
             ('right', 'right', 'shared', 'shared', 'test.cpp:6:3'),
             ('shared', 'shared', 'left', 'left', 'test.cpp:10:3'),
             ('shared', 'shared', 'sleep', 'sleep', 'test.cpp:11:3')]
    def site(family, location, target, status='possible', **fields):
        return dict(usr='shared', owner='shared', family=family, location=location,
                    callee_usr=target, status=status, operand=target, **fields)
    report = dict(call_graph_sources=(defs, calls), revision='test', scope='test',
                  binaries={'wwf_game': 'test'}, units=[], gaps=[], runtime_evidence=False,
                  sites=[site('register-index', 'test.cpp:12:3', '12'),
                         site('indirect-call', 'test.cpp:13:3', '', 'unknown'),
                         site('registry-indirect-call', 'test.cpp:14:3', '',
                              target_set='registry_dispatch_targets'),
                         site('registered-callback', 'test.cpp:15:3', 'wake')],
                  registry_dispatch_targets=['wake'])
    graph = call_graph(report)
    assert ('left', 'shared', 'call', 'test.cpp:2:3') in graph['edges']
    assert ('right', 'shared', 'call', 'test.cpp:6:3') in graph['edges']
    assert ('shared', 'sleep', 'call', 'test.cpp:11:3') in graph['edges']
    assert ('shared', 'test.cpp:11:3', 'deferred-target') in graph['open_sites']
    assert ('shared', 'test.cpp:13:3', 'indirect-call') in graph['open_sites']
    assert ('shared', 'targets:registry_dispatch_targets', 'dispatch', 'test.cpp:14:3') in graph['edges']
    assert ('targets:registry_dispatch_targets', 'wake', 'candidate', '') in graph['edges']
    assert graph['nodes']['shared']['machine_sites'] == [('test.cpp:12:3', 'register-index', '12', 'possible')]
    incoming = '\n'.join(tree(graph, ['shared'], True, 4, 8))
    assert all(name in incoming for name in ('left', 'right', 'уже показан'))
    outgoing = '\n'.join(tree(graph, ['shared'], False, 2, 8))
    assert 'возможн' not in outgoing


def check_move_wake_graph():
    first = 'c:test@S@ThreeEdgeInput>#first@F@'
    other = 'c:test@S@ThreeEdgeInput>#other@F@'
    shared = 'c:@S@MoveSequence@F@restart'
    sites = [('test.cpp:2:4', shared, ''), ('test.cpp:5:4', first + 'input', 'first'),
             ('test.cpp:5:4', other + 'input', 'other')]
    definitions = [(name, name, 'test.cpp:6:3') for name in ('wake1', 'wake2')]
    report = dict(call_graph_sources=(definitions, [
        ('register', 'register', scope + 'bind', 'bind', 'test.cpp:1:3') for scope in (first, other)
    ] + [(owner, 'input', 'sleep', 'sleep', location) for location, owner, _ in sites]),
        revision='test', scope='test', binaries={'wwf_game': 'test'}, units=[dict(ast_ok=True)],
        gaps=[], runtime_evidence=False, sites=[], move_wake_facts=[
            ('move-wake-request', owner, location, 'MoveSequence', 0, storage, '') for location, owner, storage in sites
        ] + [('move-wake-binding', first + 'bind', 'test.cpp:3:2', 'MoveSequence', 0, 'first', 'wake1'),
             ('move-wake-binding', other + 'bind', 'test.cpp:3:2', 'MoveSequence', 0, 'other', 'wake2')])
    graph = call_graph(report)
    assert len(graph['move_wakes']) == 3 and graph['open_sites'] == [(shared, 'test.cpp:2:4', 'deferred-target')]
    assert (first + 'input', 'wake1', 'move-wake', 'test.cpp:5:4') in graph['edges']
    assert (first + 'input', 'wake2', 'move-wake', 'test.cpp:5:4') not in graph['edges']
    assert (shared, 'targets:move-wake:MoveSequence:0', 'wake-set', 'test.cpp:2:4') in graph['edges']
    report['move_wake_facts'].append(('move-wake-binding', other + 'bind', 'test.cpp:3:2', 'MoveSequence', 0, 'other', ''))
    graph = call_graph(report)
    assert len(graph['move_wakes']) == 1
    assert (other + 'input', 'test.cpp:5:4', 'deferred-target') in graph['open_sites']
    assert (shared, 'test.cpp:2:4', 'deferred-target') in graph['open_sites']
    report['move_wake_facts'][-2:] = [('move-wake-binding', other + 'bind', 'test.cpp:3:2',
                                      'MoveSequence', 0, 'first', 'wake2')]
    graph = call_graph(report)
    assert (other + 'input', 'test.cpp:5:4', 'deferred-target') in graph['open_sites']


def check_powerup_wake_graph():
    family = 'PowerupCodes'
    uses = [('repeat', 1, '0'), ('advance', 2, '0'), ('padding', 3, '0'), ('start', 0, '')]
    callbacks = [('a0', 0, '0'), ('a1', 1, '0'), ('a2', 2, '0'), ('b0', 0, '1'), ('b1', 1, '1')]
    location = 'test.cpp:1:3'
    report = dict(call_graph_sources=(
        [(target, target, location) for target, _, _ in callbacks],
        [(owner, owner, 'sleep', 'sleep', location) for owner, _, _ in uses]),
        revision='test', scope='test', binaries={'wwf_game': 'test'}, units=[dict(ast_ok=True)],
        gaps=[], runtime_evidence=False, sites=[], move_wake_facts=[
            ('move-wake-request', owner, location, family, index, code, '') for owner, index, code in uses
        ] + [('move-wake-binding', 'bind_code', location, family, index, code, target)
             for target, index, code in callbacks])
    graph = call_graph(report)
    assert ('repeat', 'a1', 'move-wake', location) in graph['edges']
    assert ('advance', 'a2', 'move-wake', location) in graph['edges']
    assert ('repeat', 'b1', 'move-wake', location) not in graph['edges']
    assert ('padding', location, 'deferred-target') in graph['open_sites']
    shared = next(wake for wake in graph['move_wakes'] if wake['owner'] == 'start')
    assert shared['status'] == 'candidates' and shared['targets'] == [('a0', location), ('b0', location)]


def check_return_paths():
    provider = dict(family='returned-callback', usr='provider', callee_usr='effect', status='possible')
    partial = [dict(provider, usr='partial'),
               dict(family='unresolved-callback-return', usr='partial', status='unknown')]
    calls = [dict(family='return-indirect-call', usr='main', callee_usr=name, location=f'test.cpp:{line}',
                  status='unknown') for line, name in enumerate(('provider', 'partial', 'external'), 1)]
    pattern = dict(family='template-call-pattern', usr='pattern', location='test.cpp:5', status='excluded',
                   indexed_calls=[])
    report = dict(units=[dict(ast_ok=True)], sites=[provider, *partial, *calls, pattern])
    bind_return_dispatch(report)
    potential_paths(report, {'main'}, {})
    assert [call['status'] for call in calls] == ['possible', 'unknown', 'unknown']
    assert report['potential_indirect_edges'] == {'effect': 'test.cpp:1'}
    assert indirect_summary(report['sites']) == dict(unknown_call_sites=2, template_patterns=1,
                                                     template_patterns_with_indexed_calls=0)


def check_storage_paths():
    path = 'engine/src/test.cpp'
    flow = Flow((path,), r'\bslot\b', '', 'reviewed setter and invocation',
                (('hook', path, 'run', 'slot'),))
    files = {path: code_lines('void run() { slot(); }\nvoid set() { slot = first; }')}
    flow = replace(flow, signature=flow_signature(flow, files)[0])

    def prove(sources, missing=(), code=files):
        site = dict(family='indirect-call', usr='main', owner='run', operand='slot', location=path+':1:14',
                    status='unknown')
        report = dict(link=dict(missing_compile_commands=[]), units=[dict(ast_ok=True)], sites=[site], gaps=[],
                      callback_sources={'hook': sources},
                      open_callback_sources={'hook': missing} if missing else {})
        prove_storage_flows((flow,), code, report)
        potential_paths(report, {'main'}, {})
        return site['status'], report['potential_indirect_edges']

    source = (path+':2:14', 'first')
    assert prove([source]) == ('possible', {'first': path+':1:14'})
    assert prove([source, (path+':2:14', 'new_target')])[0] == 'possible'
    assert prove([source], missing=(path+':2:14',)) == ('unknown', {})
    assert prove([source], code={path: [*files[path], 'void replace() { slot = other; }']}) == ('unknown', {})
    assert prove([source], code={path: [*files[path], *code_lines('// slot = ignored;')]})[0] == 'possible'


def check_linked_buttons(build):
    source = (build/'xlat/moves.inc').read_text()
    programs = tables(source)
    rows = re.search(r'const uint32_t kButtonActions\[\] = \{(.*?)\};', source, re.S)
    if not rows:
        return
    buttons = tuple(int(token.strip().rstrip('u'),16) for token in rows[1].split(','))
    exe, link_map = build/'wwf_game.exe', (build/'wwf_game.map').read_text()
    wrong_slot = (buttons[0] ^ 0x20, *buttons[1:])
    try:
        compare(exe, link_map, programs, xmoves.K, wrong_slot)
    except ValueError as mismatch:
        assert str(mismatch) == 'linked button actions differ from generated slots'
    else:
        raise AssertionError('a modified button action passed the binary comparison')


def check_table_routes():
    routes = {('test', 'table'): Route(('first', 'second'), ('game/test.cpp',), 'dispatch', 'reviewed', 1)}
    def row(site, operand):
        return dict(module='test', owner_label='table', kind='code_pointer', site=site, operand=operand,
                    target=site, entry_status='inspect_caller')

    rows = [row('20', 'first'), row('40', 'second')]
    starts = {('test', 'table'): 0x20}
    assert not prove_slots(rows, set(), starts, routes)
    sources = {'game/test.cpp'}
    proofs = prove_slots(rows, sources, starts, routes)
    assert proofs['20']['status'] == 'possible' and proofs['40']['status'] == 'excluded'
    assert not prove_slots(rows[::-1], sources, starts, routes)
    assert not prove_slots([rows[0], row('50', 'second')], sources, starts, routes)
    assert not prove_slots([rows[0], row('40', 'unreviewed')], sources, starts, routes)
    spaced = {key: replace(route, offsets=(16, 64)) for key, route in routes.items()}
    assert len(prove_slots([row('30', 'first'), row('60', 'second')], sources, starts, spaced)) == 2
    assert not prove_slots(rows, sources, starts, spaced)
    detached = {key: replace(route, start=0x20, limit=None, outside_player=True) for key, route in routes.items()}
    assert not prove_slots(rows, set(), {}, detached)
    proofs = prove_slots(rows, sources, {}, detached)
    assert {site: proof['status'] for site, proof in proofs.items()} == {'20': 'excluded', '40': 'excluded'}
    assert not prove_slots([row('30', 'first'), rows[1]], sources, {}, detached)

    labels = {'SecFuncCheck': 0x100, 'InitPIC': 0x200, 'SecFuncTable': 0x300}
    first = SimpleNamespace(kind='insn', address=0x100, arg=('rets', []))
    read = SimpleNamespace(kind='insn', address=0x110, arg=('movi', ['SecFuncTable', 'a0', 'L']))
    main = SimpleNamespace(name='main', labels=labels, defs={'SecFuncCheck'}, consts={},
                           label_value=labels.__getitem__, pc_of=lambda st: st.address,
                           stmts=[first, read])
    asm = SimpleNamespace(modules=[main])
    security_slot = dict(row('300', 'RemapIO'), module='main', owner_label='SecFuncTable', target='400')
    assert prove_disabled_security_table(asm, [security_slot], [])['300']['status'] == 'excluded'
    assert not prove_disabled_security_table(asm, [security_slot], [{'site': '80', 'target': '110'}])
    first.arg = ('nop', [])
    assert not prove_disabled_security_table(asm, [security_slot], [])


def check_linked_handlers(build, programs, kind, prefix):
    handlers = [(address, record[1].rsplit(', ', 1)[-1]) for address, record in programs.items()
                if ', '+prefix in record[1]]
    if not handlers:
        return
    address, handler = handlers[0]
    other = next(target for _, target in handlers if target != handler)
    owner, rep, body, offset = programs[address]
    programs[address] = owner, rep.removesuffix(handler) + other, body, offset
    try:
        compare(build/'wwf_game.exe', (build/'wwf_game.map').read_text(), programs, xmoves.K)
    except ValueError as mismatch:
        assert str(mismatch) == f'linked {kind} handler differs at {address}'
    else:
        raise AssertionError(f'a swapped native {kind} handler passed the binary comparison')
    finally:
        programs[address] = owner, rep, body, offset


def check_drone_direct_calls():
    """The drone's DS_CALL route counts as direct only with the call, not just the comparison."""
    from indirect_map import drone_direct_calls
    code = (ROOT / 'engine/src/game/drone.cpp').read_text(encoding='utf-8')
    assert drone_direct_calls(code) == {'chrg', 'chkrun'}
    # The call taken out, the comparison kept: the block would go to the machine.
    removed = code.replace('if (step->first == S2.chrg) chrg(t);', 'if (step->first == S2.chrg) break;')
    assert removed != code
    assert drone_direct_calls(removed) == {'chkrun'}
    # The comparison taken out, the direct call kept elsewhere: the route is not this one any more.
    unguarded = code.replace('if (step->first == S2.chkrun) chkrun(t);', 'chkrun(t);')
    assert unguarded != code
    assert drone_direct_calls(unguarded) == {'chrg'}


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
    check_call_graph()
    check_move_wake_graph()
    check_powerup_wake_graph()
    check_return_paths()
    check_drone_direct_calls()
    check_storage_paths()
    check_table_routes()
    check_linked_buttons(build)
    programs=tables((build/'xlat/moves.inc').read_text())
    check_linked_handlers(build, programs, 'field', 'move_fields_')
    check_linked_handlers(build, programs, 'flow', 'move_flow_')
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
        if report['scenarios']:
            assert any(n>0 and not any(report['scenarios'][s]['counters'].values()) for s,n in w['hits'])
        assert any(k.startswith('c:@F@main') and v is None for k,v in report['potential_call_parents'].items())
    return ['typed alias and unrelated member/comment/string', 'native registration targets and potential paths',
            'decoder and rule boundaries',
            'generated owner, button action and native handler mismatches rejected against linked PE',
            '57 historical address transitions and verified original table consumers',
            'animation command witness on pinned source',
            'drone direct calls require the call itself, not only the address comparison']
