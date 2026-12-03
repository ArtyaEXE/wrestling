#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_reactions(const SymbolLookup &sym, std::string &error);
// For wrestler_hit and the special objects' collisions (CALLA of the rewritten routine).
bool react_hit_stuff(gsp_t *c);
bool react_dead_or_dying(gsp_t *c);
void bind_puppet_reaction(const Symbols &s);
bool react_puppet_even_if_dead(gsp_t *c);
bool react_ontbukl(gsp_t *c);
bool react_special(gsp_t *c);
// CALL of a reaction of the attack-mode table (a1): the rewritten one directly.
bool react_dispatch(gsp_t *c, uint32_t routine);
}
