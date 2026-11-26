#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <vector>

namespace dma_bench {
using TrapFrame = std::array<uint32_t, 3>;
inline std::vector<TrapFrame> frames;

inline bool equal_ram(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, uint32_t sp, unsigned calls)
{
    // The native C++ calls reserve the original depth without writing synthetic PCs.
    // The slot at sp - 32 is the bench caller; the IRQ frame is below the discarded CALL slots.
    const auto caller = (sp - wwf::machine::kRamBase - 32) / 8;
    return std::equal(a.begin(), a.begin() + caller - calls * 4, b.begin()) &&
           std::equal(a.begin() + caller, a.end(), b.begin() + caller);
}

inline int observe_irq(gsp_t *c)
{
    const auto sp = c->r[wwf::game::SP];
    frames.push_back({sp, wwf::game::rd_long(c, sp), wwf::game::rd_long(c, sp + 32)});
    return 0; // Observe the trap frame, then execute the original IRQ and RETI.
}

inline bool watch(uint32_t irq)
{
    frames.clear();
    return gsp_native_register(irq, 1, observe_irq, "observe DMA interrupt") != 0;
}
} // namespace dma_bench
