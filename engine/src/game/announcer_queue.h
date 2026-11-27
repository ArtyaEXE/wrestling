#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_voice_queue(const Symbols &s);
bool add_voice(gsp_t *c);
bool add_voice_if_silent(gsp_t *c);
bool announce_rope_bounce(gsp_t *c);
bool register_announcer_queue(const SymbolLookup &sym, std::string &error);
}
