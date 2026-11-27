#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_award_icons(const Symbols &s);
bool add_round_icons(gsp_t *c);
bool add_match_icons(gsp_t *c);
bool register_award_icons(const SymbolLookup &sym, std::string &error);
}
