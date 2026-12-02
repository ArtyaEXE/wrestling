#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_ladder_table(const Symbols &s);
void screen_relative_off(gsp_t *c, uint32_t object_list);
void bind_ladder_display(const Symbols &s);
bool draw_ladder_bits(gsp_t *c);
bool start_ladder_animation(gsp_t *c);
int start_ladder_scroll(gsp_t *c);
void count_ladder_opponents(gsp_t *c);
void advance_ladder(gsp_t *c);
bool init_ladder_table(gsp_t *c);
}
