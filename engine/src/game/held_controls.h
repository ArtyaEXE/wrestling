#pragma once
#include "game/game.h"

namespace wwf::game {
enum class HeldControls { both_buttons, active_buttons, active_sticks };
void get_powerp_dtime(gsp_t *c);
void get_powerk_dtime(gsp_t *c);
void bind_input_direction(const Symbols &s);
void bind_input_durations(const Symbols &s);
void update_joy_dtime(gsp_t *c);
uint32_t read_pressed_buttons(gsp_t *c);
uint32_t current_player_buttons(gsp_t *c, uint32_t player);
void bind_held_controls(const Symbols &s);
uint32_t poll_held_controls(gsp_t *c, HeldControls mode = HeldControls::both_buttons);
} // namespace wwf::game
