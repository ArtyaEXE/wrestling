// DCSSOUND.ASM uses the same three-way random selection for a light landing and a running step.
#include "game/mat_sounds.h"

namespace wwf::game {
namespace {
uint32_t bounce, run, send;
native::Probe landed("SMALL_BOUNCE"), stepped("SMALL_RUN");

bool choose_sound(gsp_t *c, uint32_t table)
{
    c->r[A0] = 2;
    { Frame random_call(c); rndrng0(c); }
    const auto address = gsp_add(c, table, c->r[A0] * 16, 0);
    c->r[A0] = rd_word(c, address);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return call(c, send); // triple_sound still has a Blocks entry.
}

bool play_running_step(gsp_t *c)
{
    native::hit(stepped);
    return choose_sound(c, run);
}
}

bool play_small_bounce(gsp_t *c)
{
    native::hit(landed);
    return choose_sound(c, bounce);
}

void bind_mat_sounds(const Symbols &s)
{
    bind_random(s);
    bounce = s("small_bounce_sounds");
    run = s("small_run_sounds");
    send = s("triple_sound");
}

bool register_mat_sounds(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_mat_sounds(s);
    const auto landing = s("SMALL_BOUNCE"), step = s("SMALL_RUN");
    if (!error.empty()) return false;
    if (!gsp_native_register(landing, 1, [](gsp_t *c) { return play_small_bounce(c) ? returns(c) : 1; }, "SMALL_BOUNCE") ||
        !gsp_native_register(step, 1, [](gsp_t *c) { return play_running_step(c) ? returns(c) : 1; }, "SMALL_RUN")) {
        error = "cannot register landing and running sounds";
        return false;
    }
    return true;
}
}
