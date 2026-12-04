// The standalone player keeps the callable entries for the shared scheduler.
#include "game/arena_bounds.h"

namespace wwf::game {

void set_collision_boxes(gsp_t *c) { rebuild_collision_box(c, Process(c).base); }
void overlap_collision(gsp_t *c) { separate_colliding_wrestler(c, Process(c).base); }

bool confine_wrestler(gsp_t *c) { return update_wrestler_bounds(c, Process(c).base); }
bool confine_attached_wrestlers(gsp_t *c) { return update_grapple_bounds(c, true); }

void bind_grapple_roster(uint32_t) {}
void load_bounds_scratch(gsp_t *, BoundsScratch &) {}
void publish_bounds_scratch(gsp_t *, const BoundsScratch &) {}

} // namespace wwf::game
