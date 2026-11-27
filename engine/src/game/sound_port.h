#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_sound_port(const Symbols &s);
bool send_sound_word(gsp_t *c);
bool register_sound_port(const SymbolLookup &sym,std::string &error);
}
