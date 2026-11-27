#pragma once
#include "../palette_fixture.h"
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <vector>

namespace prompt_bench {


inline std::vector<std::array<uint32_t, 2>> sounds;
template<bool Clobber>
int sound(gsp_t *c)
{
    sounds.push_back({c->r[wwf::game::A0], c->r[wwf::game::SP]});
    if (Clobber) {
        c->r[wwf::game::A0] = 0xa5a5;
        c->r[wwf::game::A1] = 0x5a5a;
    }
    return wwf::game::returns(c);
}

inline bool same_ram(const std::vector<uint8_t> &ram, const std::vector<uint8_t> &other, uint32_t live_sp)
{
    return palette_fixture::same_live_ram(ram, other, live_sp);
}
} // namespace prompt_bench
