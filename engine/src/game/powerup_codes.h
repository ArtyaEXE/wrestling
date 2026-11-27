#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_powerup_codes(const SymbolLookup &sym, std::string &error);
}
