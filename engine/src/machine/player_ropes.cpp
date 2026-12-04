// The standalone player calls rope effects with explicit arguments.
#include "game/rope_task.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
bool send_rope_command(gsp_t *c, const RopeCommand &command, unsigned)
{
    return apply_rope_command(c, command);
}

bool set_rope_depth(gsp_t *c, uint32_t slot, uint32_t segment, uint32_t mode, unsigned)
{
    apply_rope_depth(c, slot, segment, mode);
    return true;
}

bool shake_all_ropes(gsp_t *c)
{
    namespace G = eq::game;
    for (const auto bank : {G::ROPE_FRONT, G::ROPE_BACK, G::ROPE_LEFT, G::ROPE_RIGHT}) {
        if (!apply_rope_command(c, {bank, G::ROPE_BOUNCEUD, 2, std::nullopt})) return false;
    }
    return true;
}

ArenaRopeBounce bounce_arena_rope(gsp_t *c, uint32_t bank, uint32_t blocked_directions, bool holding, bool)
{
    const bool ok = try_bounce_side_rope(c, bank) && play_fixed_sound(c, 0x3c, holding ? 2 : 0);
    return {blocked_directions, ok};
}

bool register_rope_commands(const SymbolLookup &sym, std::string &error)
{
    bind_rope_commands({sym, error});
    return error.empty();
}
bool register_rope_process(const SymbolLookup &sym, std::string &error)
{
    return register_direct_rope_process(sym, error);
}

bool register_rope_animation(const SymbolLookup &, std::string &) { return true; }

} // namespace wwf::game
