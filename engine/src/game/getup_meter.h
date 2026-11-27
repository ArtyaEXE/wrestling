#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_getup_control(const Symbols &s);
bool hide_getup_meter(gsp_t *c);
bool hide_other_getup_meter(gsp_t *c);
bool register_recovery_meter(const SymbolLookup &sym, std::string &error);
bool register_getup_control(const SymbolLookup &sym, std::string &error);
}
