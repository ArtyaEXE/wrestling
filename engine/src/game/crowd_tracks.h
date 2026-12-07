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
// What the last advance_crowd_track left on the track, as a value (the machine's N/Z carry the same answer).
enum class CrowdTrackFrame { waiting, image, ended };
bool advance_crowd_track(gsp_t *c, uint32_t track, unsigned caller_slots = 1, CrowdTrackFrame *frame = nullptr);
bool apply_crowd_prop(gsp_t *c, uint32_t target, uint32_t parent, uint32_t sprite, unsigned caller_slots);
int resume_pin_flash(gsp_t *c, uint32_t remaining);
int resume_banner(gsp_t *c, unsigned kind, uint32_t remaining);
int resume_lifebar_sparkle(gsp_t *c, CrowdExit exit);
int resume_second_wind(gsp_t *c);
int replay_ladder_flash(gsp_t *c);
uint32_t take_wind_pause(gsp_t *c);
bool register_crowd_tracks(const SymbolLookup &sym, std::string &error);
}
