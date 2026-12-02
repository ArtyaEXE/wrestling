// DCSSOUND.ASM chooses the sound-board commands for walking, running and landing.
#include "game/sound_effects.h"
#include "game/mat_sounds.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
uint32_t bounce, run, heavy;
native::Probe landed("SMALL_BOUNCE"), stepped("SMALL_RUN"), impact("HIT_THE_MAT"), walking("WALK_SOUND");

bool choose_sound(gsp_t *c, uint32_t table)
{
    c->r[A0] = 2;
    { Frame random_call(c); rndrng0(c); }
    const auto address = gsp_add(c, table, c->r[A0] * 16, 0);
    c->r[A0] = rd_word(c, address);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return call_cpp<play_sound_effect>(c);
}

} // namespace

bool play_running_step(gsp_t *c)
{
    native::hit(stepped);
    return choose_sound(c, run);
}

bool play_small_bounce(gsp_t *c)
{
    native::hit(landed);
    return choose_sound(c, bounce);
}

bool play_heavy_landing(gsp_t *c)
{
    native::hit(impact);
    c->r[A0] = 0xc1;
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (!call_cpp<play_sound_effect>(c)) return false;
    return choose_sound(c, heavy);
}

bool play_walking_step(gsp_t *c)
{
    native::hit(walking);
    c->r[A0] = 0x46;
    c->r[A1] = rd_word(c, eq::gsp::HCOUNT);
    GSP_NZ(c, c->r[A1]);
    c->v = 0;
    c->r[A1] = gsp_srl(c, c->r[A1], 1);
    if (c->c) {
        c->r[A0] = 0x47;
        GSP_NZ(c, c->r[A0]);
        c->v = 0;
    }
    return call_cpp<play_sound_effect>(c);
}

void bind_mat_sounds(const Symbols &s)
{
    bind_random(s);
    bounce = s("small_bounce_sounds");
    run = s("small_run_sounds");
    heavy = s("MAT_HITS");
    bind_sound_effects(s);
}

bool register_mat_sounds(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_mat_sounds(s);
    const auto landing = s("SMALL_BOUNCE"), step = s("SMALL_RUN");
    const auto impact_entry = s("HIT_THE_MAT"), walk_entry = s("WALK_SOUND");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(impact_entry, [](gsp_t *c) { return play_heavy_landing(c) ? returns(c) : 1; }, "HIT_THE_MAT") ||
        !gsp_native_register_entry(walk_entry, [](gsp_t *c) { return play_walking_step(c) ? returns(c) : 1; }, "WALK_SOUND") ||
        !gsp_native_register_entry(landing, [](gsp_t *c) { return play_small_bounce(c) ? returns(c) : 1; }, "SMALL_BOUNCE") ||
        !gsp_native_register_entry(step, [](gsp_t *c) { return play_running_step(c) ? returns(c) : 1; }, "SMALL_RUN")) {
        error = "cannot register landing and running sounds";
        return false;
    }
    return true;
}
}
