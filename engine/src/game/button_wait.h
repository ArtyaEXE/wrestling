#pragma once

#include "game/game.h"

namespace wwf::game {
int start_attract_button_wait(gsp_t *c, uint32_t parent, uint32_t ticks);
void bind_button_wait(const Symbols &s);
bool register_button_wait(const Symbols &s);
bool resume_attract_screen_button_wait(gsp_t *c, uint32_t parent);
bool resume_bio_button_wait(gsp_t *c, uint32_t parent);
} // namespace wwf::game
