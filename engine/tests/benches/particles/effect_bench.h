#pragma once
#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace particle_bench {
using namespace wwf;
using namespace game;
inline bool slept;
inline int stop_at_sleep(gsp_t *c) { slept = true; c->pc = kGspBack; return 1; }
inline int stop_at_end(gsp_t *c) { slept = false; c->pc = kGspBack; return 1; }

inline bool same(const machine::Machine &a, const machine::Machine &b)
{
    const auto &c = a.cpu;
    const auto top = (c.r[SP] - machine::kRamBase) / 8;
    auto range = [&](size_t first, size_t end) {
        const auto it = std::mismatch(a.ram.begin() + first, a.ram.begin() + end, b.ram.begin() + first);
        if (it.first == a.ram.begin() + end) return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8*(it.first-a.ram.begin())), *it.first, *it.second);
        return false;
    };
    for (unsigned i = 0; i < 32; ++i) if (c.r[i] != b.cpu.r[i]) {
        std::fprintf(stderr, "register %u %08x/%08x\n", i, c.r[i], b.cpu.r[i]);
        return false;
    }
    return gsp_get_st(&c) == gsp_get_st(&b.cpu) && a.colram == b.colram && a.hcount_seed == b.hcount_seed &&
           range(0, top - 256) && range(top, a.ram.size());
}

inline bool hooks(machine::Machine &m, bool cpp)
{
    gsp_native_clear();
    gsp_ram = m.ram.data();
    auto sym = [&](const char *name) { return m.symbol(name); };
    std::string error;
    if (cpp && (!register_particle_effects(sym, error) || !register_particle_motion(sym, error) ||
                !register_particle_animation(sym, error) || !register_particle_eyes(sym, error))) return false;
    return gsp_native_register(sym("PRCSLP"), 1, stop_at_sleep, "bench sleep") &&
           gsp_native_register(sym("SUCIDE"), 1, stop_at_end, "bench end");
}
} // namespace particle_bench
