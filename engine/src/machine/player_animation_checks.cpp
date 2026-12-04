#include "game/animation_checks.h"

namespace wwf::game {

bool try_player_animation_check(gsp_t *c, uint32_t fighter, AnimationCheck check)
{
    apply_animation_check(c, fighter, check);
    return true;
}

bool invoke_reference_animation_check(gsp_t *, AnimationCheck) { return false; }
bool register_reference_animation_checks(const Symbols &) { return true; }

} // namespace wwf::game
