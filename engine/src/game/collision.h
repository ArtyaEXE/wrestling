#pragma once
#include "game/game.h"
#include <array>

namespace wwf::game {

// Outputs needed by the original COLLIS.ASM calling convention.
struct CollisionBoxResult {
    uint32_t frame, edge, width;
    bool flipped;
};
struct OverlapResult {
    std::array<uint32_t, A14 + 1> values{};
    uint16_t written = 0;
};
CollisionBoxResult build_collision_box(gsp_t *c, uint32_t fighter);
OverlapResult capture_collision_outputs(gsp_t *c, uint32_t fighter);

} // namespace wwf::game
