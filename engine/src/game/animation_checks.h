#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_animation_checks(const Symbols &s);
bool stop_backward_slide(gsp_t *c);
bool stop_backward_motion(gsp_t *c);
bool halve_backward_speed(gsp_t *c);
bool drift_from_ropes(gsp_t *c);
bool drift_to_center(gsp_t *c);
bool avoid_side_rope(gsp_t *c);
bool drive_forward(gsp_t *c);
bool super_kick_delay(gsp_t *c);
bool fling_delay(gsp_t *c);
bool hip_toss_delay(gsp_t *c);
bool check_dead_mode(gsp_t *c);
bool knock_out_drone(gsp_t *c);
bool allow_pin(gsp_t *c);
bool check_victory_pose(gsp_t *c);
bool clear_held_buttons(gsp_t *c);
}
