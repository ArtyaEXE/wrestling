#pragma once
#include "game/particles.h"
#include "../machine_compare.h"
#include "xlat/eq.h"
#include <cstdio>

namespace particle_bench {
using namespace wwf;
using namespace game;
inline bool slept;
inline int stop_at_sleep(gsp_t *c) { slept = true; c->pc = kGspBack; return 1; }
inline int stop_at_end(gsp_t *c) { slept = false; c->pc = kGspBack; return 1; }

using machine_comparison::same;

inline bool hooks(machine::Machine &m, bool cpp)
{
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    auto sym = [&](const char *name) { return m.symbol(name); };
    std::string error;
    if (cpp && (!register_particle_effects(sym, error) || !register_particle_motion(sym, error) ||
                !register_particle_animation(sym, error) || !register_particle_eyes(sym, error))) return false;
    return gsp_native_register(sym("PRCSLP"), 1, stop_at_sleep, "bench sleep") &&
           gsp_native_register(sym("SUCIDE"), 1, stop_at_end, "bench end");
}
} // namespace particle_bench
