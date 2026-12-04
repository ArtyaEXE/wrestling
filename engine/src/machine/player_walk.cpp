#include "game/walk.h"
#include "game/mproc.h"

namespace wwf::game {
bool walk_actor(gsp_t *c, uint32_t fighter)
{
    WalkDirections directions{c->r[A3], c->r[A4]};
    const bool ok = apply_walking(c, fighter, directions);
    restore_legacy_walk_operands(c, {directions.movement, directions.facing});
    return ok;
}

bool bounce_runner(gsp_t *c, uint32_t fighter)
{
    return apply_rope_bounce(c, fighter);
}

bool start_run_effect(gsp_t *c, uint32_t fighter) { return start_fighter_run(c, fighter); }

void bind_reference_walk(const Symbols &) {}
bool register_legacy_animation_run(const Symbols &) { return true; }

bool register_walk(const SymbolLookup &sym, std::string &error)
{
    bind_walk({sym, error});
    return error.empty();
}
} // namespace wwf::game
