#pragma once
#include "machine/machine.h"
#include "xlat/eq.h"
#include <array>
#include <algorithm>

namespace palette_fixture {
using namespace wwf;
inline void reset(machine::Machine &m)
{
    auto clear = [&](const char *name, unsigned bits) {
        const auto first = (m.symbol(name) - machine::kRamBase) / 8;
        std::fill_n(m.ram.begin() + first, bits / 8, 0);
    };
    clear("PALRAM", eq::sys::NUMPAL * eq::sys::PALRSIZ);
    clear("PALTRAM", eq::sys::NUMPALT * eq::sys::PALTSIZ);
    m.restore_palette_state();
}

// The complete loaded table and the corresponding vblank requests in publication order.
using State = std::array<uint32_t, eq::sys::NUMPAL + 2 * eq::sys::NUMPALT>;
inline State state(machine::Machine &m)
{
    State result{};
    auto it = result.begin();
    const auto loaded = m.symbol("PALRAM");
    for (unsigned i = 0; i < eq::sys::NUMPAL; ++i)
        *it++ = gsp_rd(&m.cpu, loaded + i * eq::sys::PALRSIZ, 32);
    const auto queue = m.symbol("PALTRAM");
    for (unsigned i = 0; i < eq::sys::NUMPALT; ++i) {
        const auto slot = queue + i * eq::sys::PALTSIZ;
        *it++ = gsp_rd(&m.cpu, slot + eq::sys::PALSRC, 32);
        *it++ = (gsp_rd(&m.cpu, slot + eq::sys::PALDEST, 16) << 16) | gsp_rd(&m.cpu, slot, 16);
    }
    return result;
}

inline bool same_live_ram(const std::vector<uint8_t> &ram, const std::vector<uint8_t> &other, uint32_t sp)
{
    const auto top = (sp - machine::kRamBase) / 8;
    return std::equal(ram.begin(), ram.begin() + top - 64, other.begin()) &&
           std::equal(ram.begin() + top, ram.end(), other.begin() + top);
}

inline bool finish_original_call(gsp_t *c)
{
    return gsp_run_until(c, c->pc, gsp_rd(c, c->r[15], 32)) != 0;
}
}
