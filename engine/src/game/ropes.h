#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_rope_animation(const Symbols &s);
bool update_rope(gsp_t *c);
bool register_rope_animation(const SymbolLookup &sym,std::string &error);
}
