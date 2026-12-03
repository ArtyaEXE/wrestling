#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_animation_motion(const Symbols &s);
uint32_t leap_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t args);
void leap_at_position(gsp_t *c, uint32_t wrestler, uint32_t args);
void slide_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t ticks, uint32_t velocity, int16_t target_area);
}
