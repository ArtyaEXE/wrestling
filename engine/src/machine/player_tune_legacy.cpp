#include "game/sound_tick.h"

namespace wwf::game {

std::optional<uint32_t> legacy_tune_target(gsp_t *, uint32_t)
{
    return std::nullopt;
}

bool dispatch_legacy_tune(gsp_t *, uint32_t)
{
    return false;
}

} // namespace wwf::game
