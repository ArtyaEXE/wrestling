#pragma once
#include "game/mproc.h"
#include "game/ropes.h"

namespace wwf::game {

enum class RopeWake { create, created, order, tick };
void bind_rope_task(const Symbols &s);
int run_rope_task(gsp_t *c, RopeWake wake);
bool register_direct_rope_process(const SymbolLookup &sym, std::string &error);

// A track returns the last sprite that was loaded, as stored by the original scheduler.
uint32_t tick_rope_track(gsp_t *c, uint32_t track, uint32_t previous_sprite);
void bind_legacy_rope_animation(const Symbols &s);
bool update_legacy_rope(gsp_t *c);

namespace rope_task {
extern native::Probe built, discarded, ticking, ordered, accepted, lower, absent;
}

namespace rope_animation {
extern native::Probe bad, image_ok, idle, hold, frame, redirect, repeat, advance, script_jump, end, single, pair;
}

} // namespace wwf::game
