#pragma once
#include "game/game.h"

namespace wwf::game {
uint32_t set_hold_target(gsp_t *c, uint32_t fighter, uint32_t source);
bool register_headhold_moves(const SymbolLookup &sym, std::string &error);
}
