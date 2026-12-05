#pragma once
#include "game/game.h"

namespace wwf::game {
bool clear_match_processes(gsp_t *c);
bool publish_created_player(gsp_t *c);
bool count_extra_wrestlers(gsp_t *c);
bool position_match_camera(gsp_t *c);
bool choose_buddies(gsp_t *c);
void choose_lineup_wrestler(gsp_t *c);
void init_joystat(gsp_t *c);
void init_joy_dtime(gsp_t *c);
bool init_special_collision_lists(gsp_t *c);
void bind_skirts(const Symbols &s);
bool init_skirts(gsp_t *c);
bool reset_ladder_renderer(gsp_t *c);
int first_match_tick(gsp_t *c);
int finish_match_wipe(gsp_t *c);
int finish_match_opening(gsp_t *c, uint32_t image_task);
bool resume_match_after_open(gsp_t *c);
bool register_match_setup(const SymbolLookup &sym,std::string &error);
}
