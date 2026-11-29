#pragma once
#include "machine_compare.h"
#include "process_pool.h"
#include "sound_writes.h"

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

struct Pair {
    machine::Machine original, candidate;
    decltype(original.ram) initial;
    unsigned runs = 0, sleeps = 0;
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
                gsp_ram = m->ram.data();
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
                if ((native && !bind(sym, error)) || !gsp_native_register(sym("PRCSLP"), 1, boundary, "observe sleep") ||
                    (observe_exit && !gsp_native_register(sym("SUCIDE"), 1, termination, "observe process exit"))) {
                    std::fprintf(stderr, "registration %s\n", error.c_str()); return 2;
                }
                const auto from = next[native];
                wake = 0;
                if (!gsp_run_until(&c, from, kGspBack) || !wake || (!c.r[A0] && wake != kGspBack) ||
                    (native && (!gsp_native_find(from) || !gsp_native_find(from)->calls))) {
                    std::fprintf(stderr, "%s stopped at tick %u\n", name, tick); return native ? 1 : 2;
                }
                next[native] = wake;
                if (!native && !expect(state, tick)) {
                    std::fprintf(stderr, "%s reference side %u case %u tick %u\n", name, side, trial, tick);
                    return 2;
                }
            }
            if (next[0] != next[1] || !machine_comparison::same(original, candidate) || sounds[0].writes != sounds[1].writes) {
                std::fprintf(stderr, "%s mismatch side %u case %u tick %u wake %08x/%08x status %08x/%08x\n",
                    name, side, trial, tick, next[0], next[1], gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu));
                return 1;
            }
            ++sleeps;
            if (next[0] == kGspBack) break;
            tick += original.cpu.r[A0];
        }
        ++runs;
        return 0;
    }
};
}
