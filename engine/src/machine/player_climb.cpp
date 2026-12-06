#include "game/climb.h"
#include "game/state_access.h"
#include "machine/machine.h"
#include "xlat/eq.h"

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

std::optional<bool> resume_wait_animation(gsp_t *c, uint32_t fighter, WaitAnimationCaller caller)
{
    auto &m = *machine::machine_of(c);
    if (const auto *motion = game::fighter_motion(m, fighter)) {
        const auto next = m.fighter_animation_exits[motion - m.fighter_motions.data()];
        if (next && (caller == WaitAnimationCaller::fighter_mode || c->fs[1] == 32)) {
            c->r[A0] = m.legacy_fighter_animation_exits[static_cast<unsigned>(*next)];
            if (caller == WaitAnimationCaller::move_program) set_result_flags(c, c->r[A0]);
            return apply_wait_animation(c, fighter, *next);
        }
    }
    c->fault = "invalid fighter animation continuation";
    c->fault_pc = fighter + eq::plyr::CODE_ADDR;
    c->stop = 1;
    return false;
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
