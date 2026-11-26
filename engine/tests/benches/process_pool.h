#pragma once
#include "game/game.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace process_bench {
using Child = std::array<uint32_t, 6>;

// Seed a real free list so both implementations create children in the game's own slots.
inline void reset(gsp_t *c, uint32_t first, uint32_t free, uint32_t active)
{
    using namespace wwf::game;
    wr_long(c, free, first);
    wr_long(c, active, 0);
    c->r[A13] = active;
    for (unsigned i = 0; i < 32; ++i) {
        const auto slot = first + i * wwf::eq::mproc::PRCSIZ;
        wr_long(c, slot, i == 31 ? 0 : slot + wwf::eq::mproc::PRCSIZ);
    }
}

inline std::vector<Child> children(gsp_t *c, uint32_t active)
{
    using namespace wwf::game;
    namespace P = wwf::eq::mproc;
    std::vector<Child> result;
    for (auto slot = rd_long(c, active); slot && result.size() <= 32; slot = rd_long(c, slot))
        result.push_back({rd_word(c, slot + P::PROCID), rd_long(c, slot + P::PWAKE),
                          rd_long(c, slot + P::PA8), rd_long(c, slot + P::PA9),
                          rd_long(c, slot + P::PA10), rd_long(c, slot + P::PA11)});
    return result;
}
}
