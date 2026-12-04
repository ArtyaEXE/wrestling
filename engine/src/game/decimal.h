#pragma once
#include "game/game.h"

namespace wwf::game {
uint32_t pack_decimal(uint32_t value);
uint32_t unpack_decimal(uint32_t packed, unsigned factor_bits);
bool register_decimal(const SymbolLookup &sym, std::string &error);
}
