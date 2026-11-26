#include "game/game.h"
#include "machine/machine.h"
#include <algorithm>
#include <cstdio>
#include <array>
#include <vector>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_skirt()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    const auto entry = sym("LOOK_FOR_PALS"), sleep = sym("PRCSLP"), exit = sym("SUCIDE"),
               pal = sym("WHICH_SKIRT_PAL");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= entry && entry < x.end; });
    auto &c = m.cpu;
    auto blank = c;
    unsigned count = 0, last = 0;
    for (unsigned pulses = 0; pulses <= 12; pulses++)
        for (unsigned late = 0; late < 4; late++)
            for (unsigned held : {0u, 1u}) {
                c = blank;
                std::fill(m.ram.begin(), m.ram.end(), 0x91);
                c.pc = entry;
                c.r[15] = 0x01278000u;
                c.budget = 10000;
                gsp_set_st(&c, 0xf0000030u);
                gsp_wr(&c, sym("_switch_addr"), 32, 0x01860000u);
                m.vmux = 0;
                auto start = c;
                auto ram = m.ram;
                using Wake = std::array<uint32_t, 4>;
                std::vector<Wake> expected_wakes, actual_wakes;
                auto run = [&](std::vector<Wake> &wakes) {
                    unsigned presses = 0;
                    bool prev = false;
                    for (unsigned t = 0; t < 50; t++) {
                        const bool pressed = t == 0 ? held != 0
                                                    : (t <= pulses * 2 && t % 2) ||
                                                          (t >= 30 && t <= 31 && (late & (1u << (t - 30))));
                        m.player[0] = pressed ? 0x20 : 0;
                        if (t && !prev && pressed) presses++;
                        prev = pressed;
                        mod->fn(&c);
                        if (c.stop) return 0u;
                        if (c.pc == exit) {
                            const unsigned values[] = {0, 0, 0, 5, 7, 2, 5, 1};
                            if (gsp_rd(&c, pal, 16) != values[presses % 8]) return 0u;
                            return t;
                        }
                        if (c.pc != sleep || c.r[0] != 1) return 0u;
                        c.pc = gsp_pop(&c);
                        if (c.pc != (pressed ? 0xff9c28a0u : 0xff9c2790u) || c.r[15] != start.r[15]) return 0u;
                        wakes.push_back({c.pc, c.r[8], c.r[10], c.r[12]});
                    }
                    return 0u;
                };
                gsp_native_clear();
                auto frames = run(expected_wakes);
                auto expected = m.ram;
                std::copy(ram.begin(), ram.end(), m.ram.begin());
                c = start;
                if (!game::register_ladder(sym, error)) return 2;
                auto ticks = run(actual_wakes);
                if (!frames || frames != ticks || expected_wakes != actual_wakes || !gsp_native_find(entry)->calls || m.ram != expected) {
                    printf("failure pulses=%u late=%u held=%u ticks=%u/%u palette=%x\n", pulses, late, held, ticks,
                           frames, gsp_rd(&c, pal, 16));
                    return 1;
                }
                last = std::max(last, ticks);
                count++;
            }
    printf(
        "%u complete sequences match physical presses modulo 8, RAM, process counters and every wake; longest %u ticks\n",
        count, last);
    return 0;
}
