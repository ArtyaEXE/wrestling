#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_player_hints(const Symbols &s);
void reset_fighter_hints(gsp_t *c, unsigned side);
bool disable_player_hint(gsp_t *c);
void disable_fighter_hint(gsp_t *c, uint32_t fighter, unsigned hint);
}
