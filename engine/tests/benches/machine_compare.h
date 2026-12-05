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
    const auto compare_bytes = [&](const uint8_t *left, const uint8_t *right, size_t length, size_t first) {
        const auto it = std::mismatch(left, left + length, right);
        if (it.first == left + length) return true;
        std::fprintf(stderr, "RAM %08x %02x/%02x\n", unsigned(machine::kRamBase + 8 * (first + (it.first - left))), *it.first, *it.second);
        return false;
    };
    const auto raw = [&](size_t first, size_t end) {
        return compare_bytes(a.ram.data() + first, b.ram.data() + first, end - first, first);
    };
    const auto base = a.cpu.sound_channel_base ? a.cpu.sound_channel_base : b.cpu.sound_channel_base;
    if (a.cpu.sound_channel_base && b.cpu.sound_channel_base && a.cpu.sound_channel_base != b.cpu.sound_channel_base)
        return false;
    auto range = [&](size_t first, size_t end) {
        const size_t start = (base - machine::kRamBase) / 8;
        const size_t finish = start + audio::Channels::bytes;
        if (!base || end <= start || first >= finish) return raw(first, end);
        const size_t lo = std::max(first, start), hi = std::min(end, finish);
        const auto a_sound = a.sound_channels.image(), b_sound = b.sound_channels.image();
        const auto *left = a.cpu.sound_channel_base ? a_sound.data() + lo - start : a.ram.data() + lo;
        const auto *right = b.cpu.sound_channel_base ? b_sound.data() + lo - start : b.ram.data() + lo;
        return raw(first, lo) && compare_bytes(left, right, hi - lo, lo) && raw(hi, end);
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
