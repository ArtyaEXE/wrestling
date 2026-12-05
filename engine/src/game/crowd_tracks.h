#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_arena_flashes(const Symbols &s);
void bind_background_actors(const Symbols &s);
bool start_arena_flashes(gsp_t *c);
void bind_crowd_cheer(const Symbols &s);
bool crowd_cheer(gsp_t *c);
bool cheer_everyone(gsp_t *c);
bool attach_crowd_flash(gsp_t *c, uint32_t sprite);
bool attach_background_actor(gsp_t *c, uint32_t callback);
void bind_crowd_tracks(const Symbols &s);
bool advance_crowd_track(gsp_t *c, uint32_t track, unsigned caller_slots = 1);
bool apply_crowd_prop(gsp_t *c, uint32_t target, uint32_t parent, uint32_t sprite, unsigned caller_slots);
bool register_crowd_tracks(const SymbolLookup &sym, std::string &error);
}
