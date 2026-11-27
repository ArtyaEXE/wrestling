#pragma once
#include "game/game.h"

namespace wwf::game {
enum class CmosSize : unsigned { byte = 1, word = 2, long_word = 4 };
void read_cmos(gsp_t *c, CmosSize size, bool advance = false);
void write_cmos(gsp_t *c, CmosSize size, bool advance = false);
bool register_cmos_access(const SymbolLookup &sym, std::string &error);
}
