#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_animation_motion(const Symbols &s);
uint32_t leap_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t args);
void leap_at_position(gsp_t *c, uint32_t wrestler, uint32_t args);
void slide_at_opponent(gsp_t *c, uint32_t wrestler, uint32_t ticks, uint32_t velocity, int16_t target_area);

struct LeapHeight {
    uint32_t value = 0;
    bool valid = false;
};

// Materialize the outgoing value when control rejoins the register-based ABI.
inline void publish_leap_height(gsp_t *c, LeapHeight &height)
{
    if (!height.valid) return;
    c->r[A3] = height.value;
    height.valid = false;
}
}
