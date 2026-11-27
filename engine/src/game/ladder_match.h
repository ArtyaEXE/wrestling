#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_ladder_match(const Symbols &s);
bool final_ladder_match(gsp_t *c);
bool eight_on_one(gsp_t *c);
bool register_ladder_match(const SymbolLookup &sym, std::string &error);
}
