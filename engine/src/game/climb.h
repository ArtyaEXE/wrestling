#pragma once
#include <optional>
#include "game/game.h"

namespace wwf::game {
enum class ExitRope { top, bottom, side };
void bind_climb_exits(const Symbols &s);
bool finish_flung_run(gsp_t *c);
bool finish_ring_entry(gsp_t *c);
std::optional<bool> resume_wait_animation(gsp_t *c);
bool confine_turnbuckle(gsp_t *c);
bool climb_start(gsp_t *c);
bool climb_in(gsp_t *c, ExitRope rope);
bool climb_out(gsp_t *c, ExitRope rope);
} // namespace wwf::game
