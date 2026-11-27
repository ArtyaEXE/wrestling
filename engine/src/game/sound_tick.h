#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_sound_tick(const Symbols &s);
bool advance_sound_tick(gsp_t *c);
bool register_sound_tick(const SymbolLookup &sym, std::string &error);
}
