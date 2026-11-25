#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder_blocks(const native::SymbolLookup &, std::string &);
}
int check_block()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= sym("MOVE_BLOC") && sym("MOVE_BLOC") < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    auto segment = [&] {
        for (unsigned i = 0; i < 100 && c.pc >= mod->start && c.pc < mod->end && !c.stop; i++)
            mod->fn(&c);
    };
    unsigned count = 0;
    for (auto addr : {sym("MOVE_BLOC"), sym("OPEN_ACROSS_MORE"), sym("MOVE_ACROSS_MORE"), sym("OPEN_NEXT_BLOC"),
                      sym("MOVE_NEXT_BLOC"), 0xff9aac20u, 0xff9ab400u, 0xff9aad30u, 0xff9ab510u})
        for (int x : {-32768, -19, -1, 0, 199, 200, 399, 400, 32767})
            for (unsigned width : {0u, 17u, 0xffffu})
                for (unsigned ticks : {1u, 2u})
                    for (int step : {-1, 0, 2})
                        for (unsigned src : {0u, 0x1000u}) {
                            c = blank;
                            std::fill(m.ram.begin(), m.ram.end(), 0x51);
                            for (int r = 0; r < 32; r++)
                                c.r[r] = 0x1234056u + r * 17u;
                            const uint32_t first = sym("PROG_BLOC_START");
                            c.r[2] = first;
                            c.r[8] = ticks;
                            c.r[9] = step;
                            c.r[10] = 3;
                            c.r[12] = 0x01230000;
                            c.r[15] = 0x01278000;
                            gsp_set_st(&c, 0xf0000030u);
                            gsp_wr(&c, c.r[15], 32, kGspBack);
                            gsp_wr(&c, c.r[12], 32, kGspBack);
                            for (unsigned i = 0; i < 14; i++) {
                                unsigned at = first + i * 192;
                                gsp_wr(&c, at, 32, 0xa0000000u | ((3u + i % 5) << 28) | 2u);
                                gsp_wr(&c, at + 32, 32, src);
                                gsp_wr(&c, at + 64, 32, 0xbeef0000u | uint16_t(x + i));
                                gsp_wr(&c, at + 96, 32, 0x30000u | width);
                                gsp_wr(&c, at + 160, 32, 0xff001234u + i * 128);
                            }
                            for (auto edge : {"TOP_LEFT", "BOT_RIGHT", "TOP_LEFT_2", "BOT_RIGHT_2"})
                                gsp_wr(&c, sym(edge), 32, 0x12340018);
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
                            if (!game::register_ladder_blocks(sym, error)) {
                                puts(error.c_str());
                                return 2;
                            }
                            segment();
                            if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || c.stop || wanted.stop ||
                                std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted) ||
                                m.ram != expected) {
                                printf("addr %x x=%d width=%u ticks=%u step=%d src=%x pc=%08x/%08x st=%08x/%08x "
                                       "ram=%d\n",
                                       addr, x, width, ticks, step, src, c.pc, wanted.pc, gsp_get_st(&c),
                                       gsp_get_st(&wanted), m.ram == expected);
                                for (int r = 0; r < 32; r++)
                                    if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                                return 1;
                            }
                            count++;
                        }
    printf("%u states at 9 entries match RAM, all registers, flags and next external PC\n", count);
    return 0;
}
