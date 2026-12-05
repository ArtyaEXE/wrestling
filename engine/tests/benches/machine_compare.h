#pragma once
#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>

namespace machine_comparison {
using namespace wwf;
using game::SP;

inline std::vector<uint8_t> ram_image(const machine::Machine &m)
{
    std::vector<uint8_t> result;
    result.reserve(m.ram.size());
    m.visit_game_ram(0, m.ram.size(), [&](const void *data, size_t size) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        result.insert(result.end(), bytes, bytes + size);
    });
    return result;
}

inline bool same_ram(const std::vector<uint8_t> &expected, const machine::Machine &m)
{
    if (expected.size() != m.ram.size()) return false;
    bool equal = true;
    size_t cursor = 0;
    m.visit_game_ram(0, m.ram.size(), [&](const void *bytes, size_t size) {
        if (equal) equal = std::memcmp(expected.data() + cursor, bytes, size) == 0;
        cursor += size;
    });
    return equal;
}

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
    auto range = [&](size_t first, size_t end) {
        bool equal = true;
        size_t start = first;
        a.visit_game_ram(first, end, [&](const void *left, size_t size) {
            if (!equal) return;
            size_t next = start;
            b.visit_game_ram(start, start + size, [&](const void *right, size_t chunk) {
                if (equal) equal = compare_bytes(static_cast<const uint8_t *>(left) + next - start,
                                                 static_cast<const uint8_t *>(right), chunk, next);
                next += chunk;
            });
            start += size;
        });
        return equal;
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
