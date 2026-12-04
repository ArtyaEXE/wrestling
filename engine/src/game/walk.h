#pragma once
#include "game/game.h"

namespace wwf::game {

// The speed boost retains the caller's two direction operands for its Z check.
struct WalkDirections {
    uint32_t movement, facing;
};
enum class WalkTrack { main, torso };

bool apply_walking(gsp_t *c, uint32_t fighter, WalkDirections &directions);
void apply_walk_velocity(gsp_t *c, uint32_t fighter, WalkDirections &directions);
bool apply_rope_bounce(gsp_t *c, uint32_t fighter);
bool start_fighter_run(gsp_t *c, uint32_t fighter);

bool walk_actor(gsp_t *c, uint32_t fighter, WalkDirections &directions);
bool bounce_runner(gsp_t *c, uint32_t fighter);
bool start_run_effect(gsp_t *c, uint32_t fighter);
void prepare_running_direction(gsp_t *c, uint32_t fighter);
bool register_legacy_animation_run(const Symbols &s);
bool animate_walk_track(gsp_t *c, uint32_t fighter, uint32_t script, WalkTrack track,
                        WalkDirections &directions, unsigned caller_slots);
bool play_walk_step(gsp_t *c, WalkDirections &directions);
void bind_reference_walk(const Symbols &s);

} // namespace wwf::game
