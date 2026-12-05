#pragma once
#include <cstdint>

struct gsp;

namespace wwf::game {

// Where the original's stack pointer stands relative to the routine being entered: the number of
// return words the original had pushed above the context whose stack is in the machine now.
// RAND mixes the stack address into the number it makes, so every draw needs it explicitly.
// A native entry (the machine has just done the CALLA) starts at 0.
using DroneDepth = uint32_t;

// drone_seekxz: the stick (MOVE_* bits) toward a place, stored as the drone's controls. Returns
// the stick; 0 when the fighter is already within `range` on both axes.
uint32_t seek_stick(gsp *cpu, uint32_t fighter, uint32_t x, uint32_t z, uint32_t range);

// drone_seek2 / drone_seek: the stick toward the opponent (drone_seek: within 70 of him).
uint32_t seek_opponent(gsp *cpu, uint32_t fighter, uint32_t opponent, uint32_t range);

// drn_getxz: the place `distance` (0-4, x20 steps) out from the opponent at `direction` (0-15).
// `ok` is false when it lies outside the ring's middle; `x`/`z` are then still the original's
// leftovers. The table is read at (direction + 20 * distance) + 4 words for x, so a direction of
// 12-15 in the last distance group reads the words after the table, as the original does.
struct DronePlace {
    bool ok;
    uint32_t x, z;
};
DronePlace drone_place_at(gsp *cpu, uint32_t opponent, uint32_t direction, uint32_t distance);

// drone_seekdirdist: hang back at the state's direction and distance from the opponent; one outside
// the ring: the nearest direction either way that is not. A passive drone drifts round him.
bool seek_direction_distance(gsp *cpu, uint32_t fighter, uint32_t opponent, uint32_t old_stick,
                             DroneDepth depth);

// drone_calcskill: the skill for the round (0-29): the ladder, a random -2..2 drawn in the round's
// first, the human side's matches and rounds won, the round, the operator's difficulty. The block
// counts start again. False when the machine stopped.
bool calculate_drone_skill(gsp *cpu, uint32_t fighter, DroneDepth depth);

// drone_main: a tick of the drone's decisions (the entry adapter and the game tick share it).
bool advance_drone_tick(gsp *cpu, uint32_t fighter);

} // namespace wwf::game
