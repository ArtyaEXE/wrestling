#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
void bind_question_cursors(const Symbols &s);
bool make_cursors(gsp_t *c);
void royal_lineup(gsp_t *c);
void bind_ladder_table(const Symbols &s);
void initialize_temporary_ladder(gsp_t *c);
void choose_available_wrestler(gsp_t *c);
void bind_ladder_opponent_art(const Symbols &s);
bool create_other_bodies(gsp_t *c);
void screen_relative_off(gsp_t *c, uint32_t object_list);
using LadderPoseCallback = bool (*)(gsp_t *);
void bind_ladder_pose_effects(const Symbols &s);
LadderPoseCallback ladder_pose_callback(uint32_t address);
void bind_ladder_display(const Symbols &s);
bool draw_ladder_bits(gsp_t *c);
uint32_t reserve_ladder_palette(gsp_t *c, uint32_t source);
std::optional<bool> try_create_ladder_chips(gsp_t *c, uint32_t parent, uint32_t shaker);
bool start_ladder_animation(gsp_t *c);
int start_ladder_scroll(gsp_t *c);
void count_ladder_opponents(gsp_t *c);
void advance_ladder(gsp_t *c);
bool init_ladder_table(gsp_t *c);
}
