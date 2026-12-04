// These entries retain the register outputs expected by translated callers.
#include "game/collision.h"

namespace wwf::game {

void set_collision_boxes(gsp_t *c)
{
    const auto box = build_collision_box(c, Process(c).base);
    c->r[A4] = box.frame;
    c->r[A1] = box.width;
    c->r[A0] = box.flipped ? gsp_sub(c, box.edge, box.width, 0) : gsp_add(c, box.edge, box.width, 0);
}

void overlap_collision(gsp_t *c)
{
    const auto output = capture_collision_outputs(c, Process(c).base);
    for (size_t reg = 0; reg < output.values.size(); ++reg)
        if (output.written & (1u << reg)) c->r[reg] = output.values[reg];
}

} // namespace wwf::game
