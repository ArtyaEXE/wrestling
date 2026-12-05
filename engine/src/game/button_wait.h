#pragma once

#include "game/game.h"
#include "game/process_frame.h"

namespace wwf::game {
int start_attract_button_wait(gsp_t *c, uint32_t parent, uint32_t ticks);
int start_attract_button_wait(gsp_t *c, ButtonWaitExit exit, uint32_t ticks);
void bind_button_wait_return(ButtonWaitExit exit, uint32_t address);
void bind_button_wait(const Symbols &s);
bool register_button_wait(const Symbols &s);
int finish_attract_screen_button_wait(gsp_t *c, ButtonWaitExit exit);
int finish_bio_button_wait(gsp_t *c, ButtonWaitExit exit);
} // namespace wwf::game
