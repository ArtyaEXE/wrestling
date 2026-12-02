#pragma once
#include "game/game.h"

namespace wwf::game {
bool display_interrupt_ready(const gsp_t *c);
bool can_deliver_display_tick(gsp_t *c, uint32_t entry);
bool deliver_display_tick(gsp_t *c, uint32_t entry);
bool handle_frame_interrupt(gsp_t *c);
int frame_interrupt(gsp_t *c);
void sample_switch_stack(gsp_t *c);
bool register_frame_interrupt(const SymbolLookup &sym, std::string &error);
}
