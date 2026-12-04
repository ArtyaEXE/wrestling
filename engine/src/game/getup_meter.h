#pragma once
#include "game/game.h"

namespace wwf::game {
struct StrikeActors;
void bind_getup_time(const Symbols &s);
bool set_strike_recovery(gsp_t *c, StrikeActors actors);
void bind_getup_control(const Symbols &s);
bool hide_getup_meter(gsp_t *c);
bool withdraw_wrestler_meter(gsp_t *c, uint32_t fighter, bool original_caller);
bool hide_other_getup_meter(gsp_t *c);
bool register_recovery_meter(const SymbolLookup &sym, std::string &error);
bool register_getup_control(const SymbolLookup &sym, std::string &error);
}
