#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <cstdio>
#include <array>
#include <vector>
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
    const auto sleep = sym("PRCSLP"), die = sym("SUCIDE");
    using Tick = std::array<uint32_t, 11>;
    unsigned count = 0;
    const auto horizontal = sym("SCREEN::NO_MOVE_LINE_X.wake"), vertical = sym("SCREEN::YOU_STAY_HERE.wake");
    if (!horizontal || !vertical || !sym("MOVE_LINE_VERT")) return 2;
    for (const auto &[entry, resumed] : {std::pair{sym("MOVE_LINE"), horizontal}, std::pair{horizontal, horizontal},
                                       std::pair{sym("MOVE_LINE_VERT"), vertical}, std::pair{vertical, vertical}})
        for (unsigned order : {1u, 2u, 5u, 6u})
            for (unsigned duration : {0u, 1u, 2u, 16u})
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
                        auto run = [&](std::vector<Tick> &ticks) {
                            // A zero duration wraps the 32-bit DSJS counter. Sample four ticks.
                            const unsigned limit = duration ? duration + 1 : 4;
                            for (unsigned tick = 0; tick < limit; ++tick) {
                                mod->fn(&c);
                                if (c.stop || (c.pc != sleep && c.pc != die)) return false;
                                const auto pc = c.pc;
                                uint32_t wake = 0;
                                if (pc == sleep) {
                                    wake = gsp_pop(&c);
                                    if (wake != resumed || c.r[0] != 1) return false;
                                    c.pc = wake;
                                }
                                if (c.r[15] != initial.r[15]) return false;
                                ticks.push_back({pc, wake, c.r[8], c.r[9], c.r[10], c.r[11], c.r[12],
                                    game::rd_long(&c, c.r[9]), game::rd_long(&c, c.r[9] + 32),
                                    game::rd_long(&c, sym("TOP_LEFT")), game::rd_long(&c, sym("BOT_RIGHT"))});
                                if (pc == die) return duration != 0;
                            }
                            return duration == 0;
                        };
                        std::vector<Tick> expected, actual;
                        gsp_native_clear();
                        if (!run(expected)) return 2;
                        auto ref = m.ram;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = initial;
                        if (!game::register_ladder(sym, error)) return 2;
                        if (!run(actual) || !gsp_native_find(entry)->calls || expected != actual || ref != m.ram) {
                            std::fprintf(stderr, "motion mismatch: entry=%08x index=%u ticks=%u direction=%x speed=%x\n",
                                         entry, order, duration, direction, velocity);
                            return 1;
                        }
                        ++count;
                    }
    std::printf("%u line processes matched bounds, position, width and wakes through exit or counter wrap\n", count);
    return 0;
}
