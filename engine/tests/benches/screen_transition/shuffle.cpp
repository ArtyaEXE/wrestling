#include "game/game.h"
#include "machine/machine.h"

#include <algorithm>
#include <array>
#include <cstdio>

namespace wwf::game {
bool register_images(const SymbolLookup &, std::string &);
bool register_screen_transition(const SymbolLookup &, std::string &);
}

int check_shuffle()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    const auto addr = sym("RANDOMIZE_TABLES");
    auto &c = m.cpu;
    const auto blank = c;
    for (unsigned seed = 0; seed < 16; ++seed)
        for (unsigned duplicate : {0u, 1u}) {
            std::array<uint32_t, 32> regs{};
            uint32_t st = 0, hcount = 0;
            std::vector<uint8_t> expected;
            for (bool cpp : {false, true}) {
                c = blank;
                std::fill(m.ram.begin(), m.ram.end(), 0x75);
                for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = seed * 317 + reg;
                c.r[SP] = 0x01278000 + seed * 32;
                c.r[A3] = 0x01230000;
                for (unsigned i = 0; i < 1280; ++i)
                    wr_long(&c, c.r[A3] + i * 32, duplicate ? i / 7 : (i * 0x9e3779b9u) ^ seed);
                gsp_set_st(&c, seed & 1 ? 0xf0000030 : 0x30);
                wr_long(&c, sym("RAND"), seed * 0x190d2491u);
                m.hcount_seed = 0x21be5600u + seed;
                gsp_native_clear();
                if (cpp && (!register_images(sym, error) || !register_screen_transition(sym, error))) return 2;
                if (!call(&c, addr)) return 2;
                // The shuffle calls RNDRNG0 1279 times. C++ has no GSP return address for that call.
                wr_long(&c, c.r[SP] - 64, 0);
                if (!cpp) {
                    expected = m.ram;
                    std::copy_n(c.r, 32, regs.begin());
                    st = gsp_get_st(&c);
                    hcount = m.hcount_seed;
                } else if (!gsp_native_find(addr)->calls || m.ram != expected || m.hcount_seed != hcount ||
                           !std::equal(regs.begin(), regs.end(), c.r) || st != gsp_get_st(&c)) {
                    std::fprintf(stderr, "shuffle seed=%u repeated=%u status=%x/%x\n", seed, duplicate, st, gsp_get_st(&c));
                    return 1;
                }
            }
        }
    std::puts("32 full 1280-entry shuffles match RAM, RNG, registers and flags");
    return 0;
}
