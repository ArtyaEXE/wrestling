#include "game/sound_tick.h"

namespace wwf::game {

std::optional<uint32_t> legacy_tune_target(gsp_t *c, uint32_t slot)
{
    return gsp_ld(c, slot, 1);
}

bool dispatch_legacy_tune(gsp_t *c, uint32_t target)
{
    // The custom guest handler borrows the original tune caller's return.
    return jump(c, target);
}

} // namespace wwf::game
