#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_life_data(const Symbols &s);
void check_combo_meter(gsp_t *c);
bool register_life_data(const SymbolLookup &sym, std::string &error);
}
