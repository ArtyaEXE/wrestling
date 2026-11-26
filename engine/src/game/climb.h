#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ExitRope { top, bottom, side };
void bind_climb_exits(const Symbols &s);
bool climb_out(gsp_t *c, ExitRope rope);
} // namespace wwf::game
