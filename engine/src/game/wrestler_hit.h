#pragma once
#include "game/game.h"

namespace wwf::game {
struct StrikeActors {
    uint32_t attacker, victim;
};

bool running_strike_reaches(gsp_t *c, StrikeActors actors);
bool resolve_wrestler_strike(gsp_t *c, StrikeActors actors);
bool register_wrestler_hit(const SymbolLookup &sym, std::string &error);
}
