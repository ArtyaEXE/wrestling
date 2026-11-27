#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_screen_shake(const Symbols &s);
bool start_screen_shake(gsp_t *c);
bool register_screen_shake(const SymbolLookup &sym, std::string &error);
}
