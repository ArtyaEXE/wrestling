#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder_scroll(const native::SymbolLookup &, std::string &);
}
int check_scroll()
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
         {sym("SET_SCROLL_SPEED"), 0xff9bb1d0u, 0xff9bb220u, sym("start_them_doing_stuff"), 0xff9bc9d0u})
        for (unsigned character : {0u, 2u, 6u, 8u, 0xffffu})
            for (unsigned z : {0u, 1u})
                for (unsigned ticks :
                     {0x80000000u, 0xffffffefu, 0xfffffff0u, 0xffffffffu, 0u, 1u, 4u, 15u, 16u, 17u}) {
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x51);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x1234056u + r * 17u;
                    c.r[8] = ticks;
                    c.r[9] = 0xffff2011u;
                    c.r[13] = 0x01231000u;
                    c.r[15] = 0x01278000u;
                    c.r[2] = 0x01216000u;
                    gsp_set_st(&c, 0xd0000030u | z << 29);
                    gsp_wr(&c, c.r[15], 32,
                           addr == 0xff9bc9d0u   ? c.r[2] + 32
                           : addr == 0xff9bb1d0u ? c.r[13]
                                                 : kGspBack);
                    gsp_wr(&c, sym("process_ptrs"), 32, c.r[13]);
                    gsp_wr(&c, c.r[13] + 0x590u, 16, character);
                    for (unsigned i = 0; i < 20; i++)
                        gsp_wr(&c, c.r[2] + i * 32, 32, 0x54300001u + i);
                    gsp_wr(&c, sym("WORLDTLX"), 32, 0xfffe8000u);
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
                               character, z, c.pc, wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted),
                               m.ram == expected);
                        for (int r = 0; r < 32; r++)
                            if (c.r[r] != wanted.r[r]) printf("r%d %08x/%08x\n", r, c.r[r], wanted.r[r]);
                        return 1;
                    }
                    count++;
                }
    printf("%u states at 5 entries match RAM, all registers, flags and next external PC\n", count);
    return 0;
}
