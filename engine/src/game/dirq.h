#pragma once
#include "game/game.h"

namespace wwf::game {
bool sample_switch_stack(gsp_t *c);
bool register_frame_interrupt(const SymbolLookup &sym, std::string &error);
}
