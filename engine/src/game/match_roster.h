#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_match_roster(const Symbols &s);
bool choose_wrestler_palette(gsp_t *c);
bool init_special_moves(gsp_t *c);
bool kill_special_moves(gsp_t *c);
bool replace_wrestler(gsp_t *c);
bool replace_arena_zombie(gsp_t *c, uint32_t fighter);
bool register_match_roster(const SymbolLookup &sym, std::string &error);
}
