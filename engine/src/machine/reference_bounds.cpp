// Register and stack outputs used by the translated arena passes.
#include "game/arena_bounds.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
uint32_t roster;
}

void bind_grapple_roster(uint32_t base) { roster = base; }

void load_bounds_scratch(gsp_t *c, BoundsScratch &out)
{
    const auto &r = c->r;
    out = {r[A0], r[A1], r[A2], r[A4], r[A5], r[A6], r[A8], r[A9], r[A14], r[A7]};
}

void publish_bounds_scratch(gsp_t *c, const BoundsScratch &out)
{
    auto &r = c->r;
    r[A0] = out.a0;
    r[A1] = out.a1;
    r[A2] = out.a2;
    r[A4] = out.a4;
    r[A5] = out.a5;
    r[A6] = out.a6;
    r[A8] = out.a8;
    r[A9] = out.a9;
    r[A14] = out.a14;
    r[A7] = out.blocked;
}

bool confine_wrestler(gsp_t *c)
{
    return apply_wrestler_bounds(c, Process(c).base, true) && !c->stop;
}

bool confine_attached_wrestlers(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = eq::game::NUM_WRES;
    r[A2] = roster;
    save_register(c, r[A13]);
    do {
        r[A13] = gsp_ld(c, r[A2], 1);
        r[A2] += c->fs[1];
        set_result_flags(c, r[A13]);
        if (!r[A13]) continue;
        r[A0] = gsp_ld(c, r[A13] + eq::plyr::ATTACH_PROC, 1);
        set_result_flags(c, r[A0]);
        record_grapple_pass(r[A0] != 0);
        if (!r[A0]) continue;
        gsp_push(c, r[A1]);
        gsp_push(c, r[A2]);
        { const Frame frame(c); set_collision_boxes(c); }
        { const Frame frame(c); if (!confine_wrestler(c)) return false; }
        r[A2] = gsp_pop(c);
        r[A1] = gsp_pop(c);
    } while (--r[A1]);
    r[A13] = restore_register(c);
    return true;
}

} // namespace wwf::game
