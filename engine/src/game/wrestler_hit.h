#pragma once
#include "game/game.h"

namespace wwf::game {
bool wrestler_hit(gsp_t *c);
bool register_wrestler_hit(const SymbolLookup &sym, std::string &error);
}
