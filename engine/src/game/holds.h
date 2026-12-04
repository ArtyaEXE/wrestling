#pragma once
#include "game/game.h"

namespace wwf::game {
bool check_hold_reversal(gsp_t *c);
bool try_hold_reversal(gsp_t *c, uint32_t wrestler);
bool register_hold_reversal(const SymbolLookup &sym, std::string &error);
}
