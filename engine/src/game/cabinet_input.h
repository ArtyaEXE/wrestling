#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_cabinet_input(const SymbolLookup &sym, std::string &error, bool free_play_entry = false);
}
