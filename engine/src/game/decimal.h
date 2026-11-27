#pragma once
#include "game/game.h"

namespace wwf::game {
bool pack_decimal(gsp_t *c);
bool unpack_decimal(gsp_t *c);
bool register_decimal(const SymbolLookup &sym, std::string &error);
}
