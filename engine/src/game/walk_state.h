#pragma once
#include "game/walk.h"

namespace wwf::game::walk_state {

struct Tables {
    uint32_t pcnt, torso_anims, leg_anims, rotate_anims, velocity_tables,
        bounce_xoffsets, bounce_anims, vln_left_rope, vln_right_rope;
};
extern Tables A;
extern native::Probe p_walk, p_sound, p_turn, p_turn_rest, p_stand, p_step, p_blocked,
    p_sv_back, p_sv_gnd, p_sv_back_z, p_risk, p_fast, p_unint, p_bounce, p_bounce_risk, p_bounce_left;

} // namespace wwf::game::walk_state
