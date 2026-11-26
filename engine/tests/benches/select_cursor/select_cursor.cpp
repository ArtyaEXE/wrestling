#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_select_cursor(const native::SymbolLookup &, std::string &);
}
int check_select_cursor()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    auto blank = c;
    unsigned count = 0;
    auto addr = sym("__blk260#place_cursor");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= addr && addr < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    for (unsigned slot = 0; slot < 8; slot++)
        for (unsigned player : {0u, 1u, 2u})
            for (unsigned first : {0u, 1u, 2u, 7u, 0xffffu})
                for (unsigned mode : {0u, 1u})
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        gsp_set_st(&c, flags);
                        for (int i = 0; i < 32; i++)
                            c.r[i] = 0x1234500u + i * 127;
                        c.r[15] = 0x01278000;
                        gsp_push(&c, kGspBack);
                        c.r[11] = slot;
                        c.r[10] = player;
                        c.r[13] = 0x01230000;
                        gsp_wr(&c, c.r[13] + 0x100, 32, 0x01235000);
                        gsp_wr(&c, c.r[13] + 0x120, 32, mode ? 0x01235000 : 0x01236000);
                        gsp_wr(&c, sym("kp_p1cursor"), 32, 0x01237000);
                        gsp_wr(&c, 0x01237000 + 0x60, 16, first);
                        c.pc = addr;
                        c.budget = 1000;
                        auto initial = c;
                        auto ram = m.ram;
                        gsp_native_clear();
                        mod->fn(&c);
                        if (c.pc != kGspBack || c.stop) return 2;
                        auto wanted = c;
                        auto expected = m.ram;
                        c = initial;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        if (!game::register_select_cursor(sym, error)) return 2;
                        mod->fn(&c);
                        // Four ordinary local registers occupy discarded stack slots in the original.
                        const auto sp = (initial.r[15] - machine::kRamBase) / 8;
                        const bool same_ram = std::equal(m.ram.begin(), m.ram.begin() + sp - 16, expected.begin()) &&
                            std::equal(m.ram.begin() + sp, m.ram.end(), expected.begin() + sp);
                        if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || !same_ram ||
                            std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x slot=%u player=%u first=%u alias=%u flags=%x/%x\n", addr,
                                   slot, player, first, mode, gsp_get_st(&c), gsp_get_st(&wanted));
                            return 1;
                        }
                        count++;
                    }
    printf("%u original and C++ cursor placements match\n", count);
    return 0;
}
