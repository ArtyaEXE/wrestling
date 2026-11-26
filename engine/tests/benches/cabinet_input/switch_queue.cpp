#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_cabinet_input(const SymbolLookup &, std::string &);
}

int check_switch_queue()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto queue = sym("switch_unstack"), cursor = sym("swstack_p"), end = sym("swstacktop");
    const auto active = sym("ACTIVE"), free = sym("FREE");
    constexpr uint32_t stack = 0x01278000, pool = 0x01230000;
    unsigned cases = 0;
    for (unsigned number = 0; number < 32; ++number)
        for (unsigned count : {0u, 1u, 8u})
            for (unsigned capacity : {0u, 1u, 3u, 8u}) {
                std::vector<uint8_t> expected;
                for (bool cpp : {false, true}) {
                    gsp_native_clear();
                    if (cpp && !register_cabinet_input(sym, error)) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0);
                    c.r[SP] = stack;
                    gsp_set_st(&c, 0x30);
                    for (unsigned r = A8; r <= A12; ++r) c.r[r] = 0x01260000 + 17 * r;
                    for (unsigned i = 0; i < capacity; ++i)
                        wr_long(&c, pool + i * 0x800, i + 1 == capacity ? 0 : pool + (i + 1) * 0x800);
                    wr_long(&c, free, capacity ? pool : 0);
                    wr_long(&c, cursor, end - 16 * count);
                    for (unsigned i = 0; i < count; ++i)
                        wr_word(&c, end - 16 * (count - i), 0xffe0u | ((number + 3 * i) & 31u));
                    if (!call(&c, queue) || c.r[SP] != stack) return 1;
                    if (!cpp) expected = m.ram;
                    else {
                        // GETPRC's discarded return word can differ. The live queue and both process lists must match.
                        const auto ret = (stack - machine::kRamBase) / 8 - 8;
                        if (!gsp_native_find(queue)->calls ||
                            !std::equal(m.ram.begin(), m.ram.begin() + ret, expected.begin()) ||
                            !std::equal(m.ram.begin() + ret + 4, m.ram.end(), expected.begin() + ret + 4)) {
                            std::fprintf(stderr, "switch=%u count=%u capacity=%u cursor=%x active=%x free=%x\n",
                                         number, count, capacity, rd_long(&c, cursor), rd_long(&c, active),
                                         rd_long(&c, free));
                            return 1;
                        }
                    }
                }
                ++cases;
            }
    std::printf("%u switch queues agree on pending input, free list and real child process records\n", cases);
    return 0;
}
