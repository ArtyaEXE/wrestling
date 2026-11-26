#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_select_cursor(const SymbolLookup &, std::string &);
}

int check_color_flash()
{
    using namespace wwf;
    using namespace game;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *name) { return m.symbol(name); };
    const auto entry = sym("FLASHME"), wake = sym("UTIL::FLASHME.wake"), obj = sym("OBJSTR");
    const auto sleeper = sym("PRCSLP"), end = sym("SUCIDE");
    const auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                  [&](const auto &module) { return entry >= module.start && entry < module.end; });
    if (!obj || !wake || mod == gsp_modules + gsp_nmodules) return 2;
    auto &c = m.cpu;
    const auto initial = c;
    for (auto busy : {0u, 1u, 0x8000u}) for (auto color : {0u, 0x1234u, 0xfffeabcdu})
        for (auto ctrl : {0u, 0xdea7b9dcu}) {
            std::vector<std::array<uint32_t, 7>> expected;
            for (bool cpp : {false, true}) {
                gsp_native_clear();
                if (cpp && !register_select_cursor(sym, error)) return 2;
                c = initial;
                c.r[SP] = sym("SPRCSTR");
                c.r[A8] = obj;
                c.r[A9] = color;
                gsp_set_st(&c, 0xf0000030);
                wr_long(&c, obj + eq::display::OCONST, 0x43210000u | busy);
                wr_long(&c, obj + eq::display::OCTRL, ctrl);
                std::vector<std::array<uint32_t, 7>> state;
                c.pc = entry;
                for (int step = 0; step < 2; ++step) {
                    c.budget = 1000;
                    mod->fn(&c);
                    const auto exit = c.pc;
                    const auto next = exit == sleeper ? gsp_pop(&c) : 0u;
                    state.push_back({exit, next, c.r[A0], c.r[SP], gsp_get_st(&c),
                                     rd_long(&c, obj + eq::display::OCONST), rd_long(&c, obj + eq::display::OCTRL)});
                    if (exit == end || next != wake) break;
                    // Another user can change the upper mode bits while the flash sleeps.
                    wr_long(&c, obj + eq::display::OCTRL, state.back()[6] ^ 0xf370);
                    c.pc = next;
                }
                if (!cpp) {
                    if (state.back()[0] != end || state.size() != (busy ? 1u : 2u)) return 2;
                    expected = state;
                } else {
                    if (!gsp_native_find(entry)->calls) return 2;
                    if (state != expected) {
                        std::fprintf(stderr, "FLASHME initial color=%x requested=%x control=%x\n", busy, color, ctrl);
                        return 1;
                    }
                }
            }
        }
    return 0;
}
