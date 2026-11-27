#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_mat_sounds(const Symbols &s);
bool play_heavy_landing(gsp_t *c);
bool play_walking_step(gsp_t *c);
bool play_running_step(gsp_t *c);
bool play_small_bounce(gsp_t *c);
bool register_mat_sounds(const SymbolLookup &sym, std::string &error);
}
