#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_announcer_voice(const Symbols &s);
bool identify_announcer(gsp_t *c);
bool play_announcer_voice(gsp_t *c);
bool register_announcer_voice(const SymbolLookup &sym, std::string &error);
}
