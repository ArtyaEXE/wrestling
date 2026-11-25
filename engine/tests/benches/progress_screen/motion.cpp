#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_motion()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    auto &c = m.cpu;
    const auto reset = c;
    const auto *mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules, [&](auto &a) {
        return a.start <= sym("MOVE_LINE") && sym("MOVE_LINE") < a.end;
    });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    unsigned count = 0, sleeps = 0;
    for (auto entry : {sym("MOVE_LINE"), sym("EXPAND_LINE"), sym("NO_MOVE_LINE_X"), 0xff9a8d60u})
        for (unsigned order : {1u, 2u, 5u, 6u})
            for (unsigned duration : {0u, 1u, 2u})
                for (unsigned direction : {0x8000u, 0xffffu, 0u, 1u})
                    for (unsigned velocity : {0xfffe1234u, 0u, 0x80000u}) {
                        c = reset;
                        std::fill(m.ram.begin(), m.ram.end(), 0x91);
                        gsp_set_st(&c, 0xf0000030u);
                        for (int i = 0; i < 32; i++)
                            c.r[i] = 0x5162637u + 17u * i;
                        c.r[8] = duration;
                        c.r[9] = sym("LINE_1") + order * 64;
                        c.r[10] = order;
                        c.r[11] = velocity;
                        c.r[13] = 0x01200000;
                        c.r[15] = 0x01250000;
                        c.pc = entry;
                        c.budget = 10000;
                        gsp_wr(&c, sym("WHICH_WAY"), 16, direction);
                        auto initial = c;
                        auto ram = m.ram;
                        gsp_native_clear();
                        mod->fn(&c);
                        auto expected = c;
                        auto ref = m.ram;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = initial;
                        if (!game::register_ladder(sym, error)) return 2;
                        mod->fn(&c);
                        if (!gsp_native_find(entry)->calls || expected.pc != c.pc || c.stop || expected.stop ||
                            ref != m.ram || gsp_get_st(&c) != gsp_get_st(&expected) ||
                            std::memcmp(c.r, expected.r, sizeof c.r)) {
                            printf("entry=%08x index=%u ticks=%u way=%x vel=%x pc=%08x/%08x ST=%08x/%08x ram=%d\n",
                                   entry, order, duration, direction, velocity, c.pc, expected.pc, gsp_get_st(&c),
                                   gsp_get_st(&expected), ref == m.ram);
                            for (int i = 0; i < 32; i++)
                                if (c.r[i] != expected.r[i]) printf("r%d %x/%x\n", i, c.r[i], expected.r[i]);
                            return 1;
                        }
                        sleeps += c.pc == sym("PRCSLP");
                        count++;
                    }
    printf("%u single steps match full RAM, all registers, status and PC: %u sleeps, %u exits\n", count, sleeps,
           count - sleeps);
    return 0;
}
