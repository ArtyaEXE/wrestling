#pragma once
#include "game/game.h"

namespace wwf::game {
bool reset_next_round(gsp_t *c);
void bind_round_reset(const Symbols &s);
bool set_current_player_pointer(gsp_t *c);
bool place_starting_wrestler(gsp_t *c);
bool init_wrestler_animation(gsp_t *c);
bool refresh_round_wrestler(gsp_t *c);
bool mark_raised_arm(gsp_t *c);
bool restore_human_control(gsp_t *c);
bool advance_drone_ai(gsp_t *c);
bool calculate_drone_skill(gsp_t *c);
bool execute_fighter_move(gsp_t *c);
void bind_pin_escape(const Symbols &s);
bool finish_pin_escape_count(gsp_t *c);
bool register_round_reset(const SymbolLookup &sym, std::string &error);
}
