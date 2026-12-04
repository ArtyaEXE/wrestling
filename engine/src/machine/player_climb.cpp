#include "game/climb.h"

namespace wwf::game {

RopeCrossingResult try_cross_rope(gsp_t *c, uint32_t fighter, ExitRope rope,
                                RopeCrossing crossing, uint32_t blocked_directions)
{
    return apply_rope_crossing(c, fighter, rope, crossing, blocked_directions);
}

TurnbuckleAttempt request_turnbuckle_climb(gsp_t *c, uint32_t fighter, uint32_t stick)
{
    return apply_turnbuckle_climb(c, fighter, stick);
}

std::optional<bool> resume_wait_animation(gsp_t *c, uint32_t fighter, uint32_t continuation)
{
    return apply_wait_animation(c, fighter, continuation);
}

bool confine_turnbuckle_callback(gsp_t *c)
{
    apply_turnbuckle_bounds(c, Process(c).base);
    return true;
}

bool register_climb(const SymbolLookup &symbol, std::string &error)
{
    const Symbols s{symbol, error};
    bind_turnbuckle(s);
    bind_climb_exits(s);
    return error.empty();
}
}
