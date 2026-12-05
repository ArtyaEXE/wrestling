#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_announcer_voice(const Symbols &s);
bool announcer_available(gsp_t *c, uint32_t request);
bool call_announcer_voice(gsp_t *c, uint32_t request, uint32_t &queue_ticks);
bool register_announcer_voice(const SymbolLookup &sym, std::string &error);
}
