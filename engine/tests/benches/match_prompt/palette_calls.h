#pragma once
#include "../palette_fixture.h"
#include "../sound_writes.h"
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <array>
#include <vector>

namespace prompt_bench {

inline bool same_ram(const std::vector<uint8_t> &ram, const std::vector<uint8_t> &other, uint32_t live_sp,
                     const std::vector<sound_bench::Write> &writes = {})
{
    auto bottom = live_sp - 64 * 8;
    // After each observed write SNDSND pushes one more return word to call poll_sirq.
    for (const auto &event : writes) bottom = std::min(bottom, event[1] - 32);
    const auto first = (bottom - wwf::machine::kRamBase) / 8, top = (live_sp - wwf::machine::kRamBase) / 8;
    return std::equal(ram.begin(), ram.begin() + first, other.begin()) &&
           std::equal(ram.begin() + top, ram.end(), other.begin() + top);
}
} // namespace prompt_bench
