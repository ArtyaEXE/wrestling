#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_wrestler_sprites(const Symbols &s);
bool layout_wrestler_sprites(gsp_t *c);
bool register_wrestler_sprites(const SymbolLookup &sym,std::string &error);
}
