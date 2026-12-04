#pragma once
#include "game/game.h"

namespace wwf::game {

// Scratch outputs for the translated WRESTLE callers. Rules take their
// inputs from the fighter and arena, with these values published at calls.
struct BoundsScratch {
    uint32_t a0, a1, a2, a4, a5, a6, a8, a9, a14, blocked;
};
void load_bounds_scratch(gsp_t *c, BoundsScratch &out);
void publish_bounds_scratch(gsp_t *c, const BoundsScratch &out);
bool apply_wrestler_bounds(gsp_t *c, uint32_t fighter, bool original_caller);
bool update_grapple_bounds(gsp_t *c, bool caller_has_return_slot = false);
void bind_grapple_roster(uint32_t roster);
void record_grapple_pass(bool holding);

} // namespace wwf::game
