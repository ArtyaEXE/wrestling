#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_screen_transition(const native::SymbolLookup &, std::string &);
}
int check_transition()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules, [&](auto &x) {
        return x.start <= sym("OPEN_SCREEN_LINE") && sym("OPEN_SCREEN_LINE") < x.end;
    });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    auto segment = [&] {
        for (unsigned i = 0; i < 100 && c.pc >= mod->start && c.pc < mod->end && !c.stop; i++)
            mod->fn(&c);
    };
    unsigned count = 0;
    for (auto addr : {sym("OPEN_SCREEN_LINE"), sym("CLOSE_SCREEN_LINE"), sym("SET_INITIAL_LINES"), 0xff9a7e40u,
                      0xff9a7f40u, 0xff9a8130u, 0xff9a81e0u, 0xff9a82e0u, 0xff9a8430u, 0xff9a84a0u, 0xff9a84f0u,
                      0xff9a85f0u, 0xff9a8660u, 0xff9a86b0u, 0xff9a8720u, sym("NO_CLEAR_OUT_PALS")})
        for (unsigned mode : {1u, 2u})
            for (unsigned delay : {0xfffffffeu, 0u, 2u})
                for (unsigned idx : {1u, 6u})
                    for (unsigned ticks : {0u, 5u})
                        for (unsigned z : {0u, 1u}) {
                            c = blank;
                            std::fill(m.ram.begin(), m.ram.end(), 0x51);
                            for (int r = 0; r < 32; r++)
                                c.r[r] = 0x1234056u + r * 17u;
                            c.r[8] = ticks;
                            c.r[9] = delay;
                            c.r[10] = idx;
                            c.r[12] = 0x01230000;
                            c.r[15] = 0x01278000;
                            gsp_set_st(&c, 0xd0000030u | z << 29);
                            gsp_wr(&c, c.r[12], 32, kGspBack);
                            gsp_wr(&c, c.r[15], 32, kGspBack);
                            gsp_wr(&c, sym("GAMSTATE"), 16, mode);
                            gsp_wr(&c, sym("WHAT_SPEED"), 16, ticks);
                            gsp_wr(&c, sym("LINE_START"), 32, sym("LINE_1") + 64 * z);
                            c.pc = addr;
                            c.budget = 10000;
                            auto initial = c;
                            auto ram = m.ram;
                            gsp_native_clear();
                            segment();
                            auto wanted = c;
                            auto expected = m.ram;
                            std::copy(ram.begin(), ram.end(), m.ram.begin());
                            c = initial;
                            if (!game::register_screen_transition(sym, error)) {
                                puts(error.c_str());
                                return 2;
                            }
                            segment();
                            if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || c.stop || wanted.stop ||
                                std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted) ||
                                m.ram != expected) {
                                printf("addr %x delay=%x idx=%u ticks=%u mode=%u z=%u pc=%08x/%08x st=%08x/%08x "
                                       "ram=%d\n",
                                       addr, delay, idx, ticks, mode, z, c.pc, wanted.pc, gsp_get_st(&c),
                                       gsp_get_st(&wanted), m.ram == expected);
                                for (int r = 0; r < 32; r++)
                                    if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                                return 1;
                            }
                            count++;
                        }
    printf("%u states at 16 entries match RAM, all registers, flags and next external PC\n", count);
    return 0;
}
