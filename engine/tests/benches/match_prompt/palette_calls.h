#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <vector>

namespace prompt_bench {
inline std::vector<std::array<uint32_t, 2>> palette_calls;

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

inline int palette(gsp_t *c)
{
    const auto requested = c->r[wwf::game::A0];
    palette_calls.push_back({requested, c->r[wwf::game::SP]});
    c->r[wwf::game::A0] = wwf::native::mov(c, (requested >> 4) & 0xffffu);
    return wwf::game::returns(c);
}

inline bool same_ram(const std::vector<uint8_t> &ram, const std::vector<uint8_t> &other, uint32_t live_sp)
{
    const auto sp = (live_sp - wwf::machine::kRamBase) / 8;
    return std::equal(ram.begin(), ram.begin() + sp - 64, other.begin()) &&
           std::equal(ram.begin() + sp, ram.end(), other.begin() + sp);
}
} // namespace prompt_bench
