#pragma once
#include "game/game.h"

namespace wwf::game {
void advance_particle(gsp_t *c);
void bounce_particle(gsp_t *c);
void place_particle(gsp_t *c);
void place_particle_with_shadow(gsp_t *c);
bool register_particle_motion(const SymbolLookup &sym, std::string &error);
}
