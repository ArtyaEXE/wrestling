// The standalone player keeps the callable entries for the shared scheduler.
#include "game/game.h"

namespace wwf::game {

void set_collision_boxes(gsp_t *c) { rebuild_collision_box(c, Process(c).base); }
void overlap_collision(gsp_t *c) { separate_colliding_wrestler(c, Process(c).base); }

} // namespace wwf::game
