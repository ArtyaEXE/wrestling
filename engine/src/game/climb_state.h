#pragma once
#include "game/climb.h"

namespace wwf::game::climb_state {
struct Corner {
    uint32_t process_ptrs, face_turnbuckle, climb_anims, climb;
};
struct Entrances {
    uint32_t top, bottom, side, jump, left_edge, right_edge, left_rope, right_rope;
};
struct Exits {
    uint32_t pcnt, top, bottom, side, roll, after_turn, flung;
};

extern Corner A;
extern Entrances entrances;
extern Exits exits;
extern native::Probe p_corner, p_taken, p_climbs, p_turn, p_climb;
extern native::Probe outside, inside, held, climbed, turned, zombie, enter, turn_in, escape;
}
