#pragma once
#include "machine_compare.h"
#include "process_pool.h"
#include "sound_writes.h"
#include "game/mproc.h"

namespace watcher_bench {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;
struct Instance {
    machine::Machine &m;
    gsp_t &cpu;
    uint32_t process, fighter, opponent;
    void word(uint32_t field, uint32_t value) { wr_word(&cpu, fighter + field, value); }
    void opponent_word(uint32_t field, uint32_t value) { wr_word(&cpu, opponent + field, value); }
    void edge(uint32_t value)
    {
        word(P::STICK_REL_NEW, value & G::J_ALL);
        word(P::BUT_VAL_DOWN, (value & ~G::J_ALL) >> 4);
    }
};
using Register = bool (*)(const SymbolLookup &, std::string &);
inline uint32_t wake;
inline int boundary(gsp_t *c) { wake = gsp_pop(c); c->pc = kGspBack; return 1; }
inline int termination(gsp_t *c) { wake = kGspBack; c->pc = kGspBack; return 1; }

inline bool direct_task_exit(machine::Machine &m, uint32_t address, bool observe_exit = false)
{
    auto &c = m.cpu;
    const auto *entry = gsp_native_find_entry(address);
    if (!entry) return false;
    const auto slot = c.r[A13];
    const auto saved_fighter = rd_long(&c, slot + eq::mproc::PA8);
    const auto saved_ticks = rd_long(&c, slot + eq::mproc::PA11);
    wr_long(&c, slot + eq::mproc::PA8, c.r[A8]);
    wr_long(&c, slot + eq::mproc::PA11, c.r[A11]);
    c.pc = address;
    const auto previous_slice = c.running_slice;
    c.running_slice = GSP_DIRECT_TASK;
    m.process_frame.phase = ProcessFrame::dispatching;
    m.process_frame.return_slot = c.r[SP];
    const bool handled = entry->fn(&c) != 0;
    const auto result = m.process_frame.yielded;
    m.process_frame = {};
    c.running_slice = previous_slice;
    wr_long(&c, slot + eq::mproc::PA8, saved_fighter);
    wr_long(&c, slot + eq::mproc::PA11, saved_ticks);
    if (!handled || c.stop || !result) return false;
    if (result->kind == TaskExit::sleep) wake = result->wake;
    else if (observe_exit && result->kind == TaskExit::end) wake = kGspBack;
    else return false;
    return true;
}

inline bool same_boundary(const machine::Machine &original, const machine::Machine &candidate,
                          bool direct, bool ended)
{
    // Sleeps save A7-A12. The duration in A0 matters only when a task sleeps.
    const auto scratch = (1u << A1) | (1u << A14) | (ended ? 1u << A0 : 0);
    return machine_comparison::same(original, candidate, 256, direct ? scratch : 0,
                                    direct ? 0x0fffffffu : UINT32_MAX);
}

inline bool same_sound(const sound_bench::Output &original, const sound_bench::Output &candidate, bool direct)
{
    if (!direct) return original.writes == candidate.writes;
    // A direct task preserves sound traffic without preserving its caller's scratch state.
    return std::equal(original.writes.begin(), original.writes.end(), candidate.writes.begin(), candidate.writes.end(),
                      [](const auto &a, const auto &b) { return a[0] == b[0]; });
}

struct Pair {
    machine::Machine original, candidate;
    decltype(original.ram) initial;
    unsigned runs = 0, sleeps = 0, direct_runs = 0;
    bool verify_direct_wakes = false;
    bool init()
    {
        std::string error;
        if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return false;
        initial = original.ram;
        return true;
    }

    // Feed each machine the same edges at game ticks. Long sleeps skip ticks,
    // and the wake following the final action can be observed explicitly.
    template<class Input, class Expect>
    int compare(const char *name, unsigned side, unsigned trial, unsigned last, Register bind, Input inputs, Expect expect,
                bool observe_exit = false)
    {
        if (const int rc = compare_wakes(name, side, trial, last, bind, inputs, expect, observe_exit, false)) return rc;
        if (verify_direct_wakes) return compare_wakes(name, side, trial, last, bind, inputs, expect, observe_exit, true);
        return 0;
    }

private:
    template<class Input, class Expect>
    int compare_wakes(const char *name, unsigned side, unsigned trial, unsigned last, Register bind, Input inputs, Expect expect,
                      bool observe_exit, bool direct)
    {
        const auto entry = original.symbol(name);
        const auto process = original.symbol("SPRCSTR");
        const auto fighter = process + (1 + side) * eq::mproc::SPRCSIZ;
        const auto opponent = process + 3 * eq::mproc::SPRCSIZ;
        uint32_t next[] = {entry, entry};
        sound_bench::Output sounds[2];
        for (unsigned tick = 0; tick <= last;) {
            for (auto *m : {&original, &candidate}) {
                const bool native = m == &candidate;
                if (!tick) m->ram = initial;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                auto sym = [&](const char *n){ return m->symbol(n); };
                Instance state{*m, c, process, fighter, opponent};
                if (!tick) {
                    gsp_set_st(&c, side ? 0xf0000030 : 0x30);
                    for (auto &r : c.r) r = 0;
                    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A13] = process;
                    c.r[A8] = fighter;
                    state.word(P::PLYR_SIDE, side);
                    state.word(P::PLYRNUM, side);
                    state.word(P::CLOSEST_NUM, 3);
                    wr_long(&c, sym("process_ptrs") + 3 * 32, opponent);
                    wr_long(&c, fighter + P::WHOIHIT, opponent);
                    wr_long(&c, fighter + P::WHOHITME, opponent + eq::mproc::SPRCSIZ);
                    sounds[native].attach(*m);
                    sound_bench::prepare(*m);
                }
                inputs(state, tick);
                std::string error;
                const bool direct_candidate = direct && native;
                if ((native && !bind(sym, error)) ||
                    (direct_candidate ? !register_process_lifecycle(sym, error) :
                     !gsp_native_register(sym("PRCSLP"), 1, boundary, "observe sleep")) ||
                    (observe_exit && !direct_candidate && !gsp_native_register(sym("SUCIDE"), 1, termination, "observe process exit"))) {
                    std::fprintf(stderr, "registration %s\n", error.c_str()); return 2;
                }
                const auto from = next[native];
                wake = 0;
                const bool handled = direct_candidate ? direct_task_exit(*m, from, observe_exit) :
                    gsp_run_until(&c, from, kGspBack) != 0;
                if (!handled || !wake || (!c.r[A0] && wake != kGspBack) ||
                    (native && !direct_candidate && (!gsp_native_find(from) || !gsp_native_find(from)->calls))) {
                    std::fprintf(stderr, "%s stopped at tick %u\n", name, tick); return native ? 1 : 2;
                }
                next[native] = wake;
                if (!native && !expect(state, tick)) {
                    std::fprintf(stderr, "%s reference side %u case %u tick %u\n", name, side, trial, tick);
                    return 2;
                }
            }
            if (next[0] != next[1] ||
                !same_boundary(original, candidate, direct, next[0] == kGspBack) ||
                !same_sound(sounds[0], sounds[1], direct)) {
                std::fprintf(stderr, "%s %s mismatch side %u case %u tick %u wake %08x/%08x status %08x/%08x\n",
                    name, direct ? "direct" : "legacy", side, trial, tick, next[0], next[1],
                    gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu));
                return 1;
            }
            if (!direct) ++sleeps;
            if (next[0] == kGspBack) break;
            tick += original.cpu.r[A0];
        }
        if (direct) ++direct_runs;
        else ++runs;
        return 0;
    }
};
}
