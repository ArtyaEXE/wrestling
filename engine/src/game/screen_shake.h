#pragma once
#include "game/mproc.h"

namespace wwf::game {
void bind_screen_shake(const Symbols &s);
bool start_screen_shake(gsp_t *c);
bool try_start_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &inherited);
bool register_screen_shake(const SymbolLookup &sym, std::string &error);
}
