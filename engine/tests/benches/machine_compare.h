#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>

namespace machine_comparison {
using namespace wwf;
using game::SP;
inline bool same(const machine::Machine &a, const machine::Machine &b, size_t discarded_stack_bytes = 256,
                 uint32_t ignored_registers = 0, uint32_t status_mask = UINT32_MAX)
{
    const auto &c = a.cpu;
    const auto top = (c.r[SP] - machine::kRamBase) / 8;
    auto range = [&](size_t first, size_t end) {
        const auto it = std::mismatch(a.ram.begin() + first, a.ram.begin() + end, b.ram.begin() + first);
        if (it.first == a.ram.begin() + end) return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8*(it.first-a.ram.begin())), *it.first, *it.second);
        return false;
    };
    for (unsigned i = 0; i < 32; ++i) if (!(ignored_registers & (1u << i)) && c.r[i] != b.cpu.r[i]) {
        std::fprintf(stderr, "register %u %08x/%08x\n", i, c.r[i], b.cpu.r[i]);
        return false;
    }
    return ((gsp_get_st(&c) ^ gsp_get_st(&b.cpu)) & status_mask) == 0 &&
           a.colram == b.colram && a.hcount_seed == b.hcount_seed &&
           range(0, top - discarded_stack_bytes) && range(top, a.ram.size());
}
} // namespace machine_comparison
