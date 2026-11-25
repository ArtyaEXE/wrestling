#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder_scroll(const native::SymbolLookup &, std::string &);
}
int check_ladder()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules, [&](auto &x) {
        return x.start <= sym("SET_SCROLL_SPEED") && sym("SET_SCROLL_SPEED") < x.end;
    });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    auto segment = [&] {
        for (unsigned i = 0; i < 100 && c.pc >= mod->start && c.pc < mod->end && !c.stop; i++)
            mod->fn(&c);
    };
    unsigned count = 0;
    for (auto addr :
         {sym("MOVE_PROGRESS"), 0xff9ba1b0u, 0xff9ba1f0u, 0xff9ba240u, 0xff9ba270u, 0xff9ba2b0u, 0xff9ba360u,
          0xff9ba3f0u, sym("no_other_players"), sym("STILL_PROGRESS"), 0xff9ba4f0u, 0xff9ba520u, 0xff9ba560u,
          0xff9ba630u, sym("NO_START_TAUNTS"), sym("EXIT_PROGRESS"), 0xff9ba6d0u, 0xff9ba700u})
        for (unsigned mask : {0u, 1u, 2u, 3u})
            for (unsigned z : {0u, 1u})
                for (unsigned ticks : {0xffffffffu, 0u, 1u, 79u, 80u, 81u, 90u}) {
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x51);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x1234056u + r * 17u;
                    c.r[8] = ticks;
                    c.r[9] = 0x00040000;
                    c.r[13] = 0x01231000u;
                    c.r[15] = 0x01278000u;
                    c.r[12] = 0x01254000;
                    gsp_set_st(&c, 0xd0000030u | z << 29);
                    gsp_wr(&c, c.r[15], 32, c.r[13]);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[12] + 32, 32, ticks);
                    for (unsigned i = 0; i < 4; i++) {
                        auto proc = 0x01260000 + 0x2000 * i;
                        gsp_wr(&c, proc + 0x590, 16, i);
                        gsp_wr(&c, sym("process_ptrs") + 32 * i, 32,
                               (i < 2 || (mask & (1u << (i - 2)))) ? proc : 0);
                    }
                    gsp_wr(&c, c.r[13] + 0x590u, 16, 1);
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
                    if (!game::register_ladder_scroll(sym, error)) {
                        puts(error.c_str());
                        return 2;
                    }
                    segment();
                    if (!gsp_native_find(addr)->calls || c.pc != wanted.pc || c.stop || wanted.stop ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted) ||
                        m.ram != expected) {
                        printf("addr %x ticks=%x char=%u z=%u pc=%08x/%08x st=%08x/%08x ram=%d\n", addr, ticks,
                               mask, z, c.pc, wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted), m.ram == expected);
                        for (int r = 0; r < 32; r++)
                            if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                        return 1;
                    }
                    count++;
                }
    printf("%u states at 18 entries match RAM, all registers, flags and next external PC\n", count);
    return 0;
}
