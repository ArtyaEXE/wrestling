#pragma once
#include "game/game.h"

namespace wwf::game {
bool handle_frame_interrupt(gsp_t *c);
int frame_interrupt(gsp_t *c);
void sample_switch_stack(gsp_t *c);
bool register_frame_interrupt(const SymbolLookup &sym, std::string &error);
}
