#pragma once
#include <optional>
#include "game/fighter_motion.h"
#include "game/game.h"

namespace wwf::game {
enum class ExitRope { top, bottom, side };
enum class RopeCrossing { enter, leave };

struct RopeCrossingResult {
    uint32_t blocked_directions;
    bool ok;
};
struct TurnbuckleAttempt {
    bool climbing;
    bool ok;
    uint32_t walk_input;
    std::optional<uint32_t> approach;
};

void bind_climb_exits(const Symbols &s);
bool finish_flung_run(gsp_t *c);
bool finish_flung_run_for(gsp_t *c, uint32_t fighter);
RopeCrossingResult apply_rope_crossing(gsp_t *c, uint32_t fighter, ExitRope rope,
                                      RopeCrossing crossing, uint32_t blocked_directions);
RopeCrossingResult try_cross_rope(gsp_t *c, uint32_t fighter, ExitRope rope,
                                 RopeCrossing crossing, uint32_t blocked_directions);
TurnbuckleAttempt apply_turnbuckle_climb(gsp_t *c, uint32_t fighter, uint32_t stick);
TurnbuckleAttempt request_turnbuckle_climb(gsp_t *c, uint32_t fighter, uint32_t stick);
// Publishes an attempt the way the original climb_turnbuckle leaves it: the carry is the answer, and a
// declined climb leaves the walk inputs the follow-up reads. The return value is the continuation.
bool publish_turnbuckle_attempt(gsp_t *c, const TurnbuckleAttempt &attempt);
// A move program's corner attempt: `climbing` is the answer its branch reads (the original's carry).
bool attempt_move_turnbuckle(gsp_t *c, bool &climbing);
bool attempt_move_turnbuckle(gsp_t *c);
enum class WaitAnimationCaller { fighter_mode, move_program };
bool apply_wait_animation(gsp_t *c, uint32_t fighter, FighterAnimationExit exit);
std::optional<bool> resume_wait_animation(gsp_t *c, uint32_t fighter, WaitAnimationCaller caller);
void apply_turnbuckle_bounds(gsp_t *c, uint32_t fighter);
bool confine_turnbuckle_callback(gsp_t *c);
} // namespace wwf::game
