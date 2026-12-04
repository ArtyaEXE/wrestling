#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_player_hints(const Symbols &s);
bool reset_player_hints(gsp_t *c);
bool disable_player_hint(gsp_t *c);
void disable_fighter_hint(gsp_t *c, uint32_t fighter, unsigned hint);
}
