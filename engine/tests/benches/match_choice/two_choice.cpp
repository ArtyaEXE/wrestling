#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_match_choice(const native::SymbolLookup &, std::string &);
}
int check_two_choice()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto hi = sym("ind_select"), flash = 0xff9b7bf0u;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= hi && hi < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sl = sym("PRCSLP"), pal = sym("pal_getf");
    const auto sound = sym("triple_sound"), btn = sym("get_but_val_cur"), stick = sym("get_stick_val_cur"),
               get = sym("GETPRC");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {hi, flash})
        for (unsigned choice : {0u, 1u, 2u, 3u, 0x80u})
            for (unsigned picked : {0u, 1u, 2u, 3u, 4u})
                for (unsigned press : {0u, 1u, 2u, 3u})
                    for (unsigned direction : {0u, 1u, 2u, 3u, 4u}) {
                        if (addr == hi && (choice || picked)) continue;
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x98765u + r * 17u;
                        c.r[12] = 0x01270000;
                        c.r[15] = 0x01278000;
                        gsp_set_st(&c, 0xf0000030u);
                        gsp_wr(&c, c.r[12], 32, kGspBack);
                        gsp_wr(&c, c.r[15], 32, kGspBack);
                        c.r[9] = choice;
                        c.r[11] = 4;
                        gsp_wr(&c, sym("p1sel"), 16, picked & 1);
                        gsp_wr(&c, sym("p2sel"), 16, picked >> 1);
                        if (addr == flash) {
                            c.r[12] -= 64;
                            gsp_wr(&c, c.r[12], 32, 0x5500);
                            gsp_wr(&c, c.r[12] + 32, 32, 0x80000000u);
                        }
                        for (unsigned i = 0; i < 4; i++)
                            gsp_wr(&c, sym("pcurs_obj") + 32 * i, 32, 0x01240000 + 0x800 * i);
                        for (unsigned i = 0; i < 12; i++) {
                            const uint32_t sprite = 0x01230000 + i * 0x800;
                            gsp_wr(&c, sym("sel_objects") + 32 * i, 32, sprite);
                            gsp_wr(&c, sprite + 0xf0, 16, 0x82);
                        }
                        c.pc = addr;
                        c.budget = 500000;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](std::vector<State> &events) {
                            unsigned ticks = 0;
                            for (unsigned i = 0; i < 80000 && c.pc != kGspBack && !c.stop; i++) {
                                if (c.pc >= mod->start && c.pc < mod->end) {
                                    mod->fn(&c);
                                    continue;
                                }
                                State e{};
                                e[0] = c.pc;
                                e[1] = gsp_get_st(&c);
                                e[2] = gsp_rd(&c, c.r[15], 32);
                                std::copy_n(c.r, 32, e.begin() + 3);
                                events.push_back(e);
                                if (c.pc == pal)
                                    c.r[0] = native::mov(&c, (c.r[0] >> 4) & 0xffffu);
                                else if (c.pc == sl)
                                    ++ticks;
                                else if (c.pc == btn)
                                    c.r[0] = native::mov(&c, ticks >= 2 && (press & (1u << c.r[0])) ? 0x20 : 0);
                                else if (c.pc == stick)
                                    c.r[0] =
                                        native::mov(&c, ticks <= 3 ? (c.r[0] ? direction : (direction ^ 3)) : 0);
                                else if (c.pc == get) {
                                    c.r[10] = 0x1234;
                                    c.r[11] = 0x5678;
                                } else if (c.pc != sound) {
                                    printf("unexpected target %08x\n", c.pc);
                                    return false;
                                }
                                c.pc = gsp_pop(&c);
                            }
                            return c.pc == kGspBack && !c.stop;
                        };
                        std::vector<State> actual, want;
                        gsp_native_clear();
                        if (!run(want)) return 2;
                        auto expected = m.ram;
                        auto wanted = c;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = initial;
                        if (!game::register_match_choice(sym, error)) return 2;
                        if (!run(actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                            std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                   "st=%x/%x\n",
                                   addr, choice, picked, direction, m.ram == expected, actual.size(), want.size(),
                                   gsp_get_st(&c), gsp_get_st(&wanted));
                            for (size_t j = 0; j < std::min(actual.size(), want.size()); j++)
                                if (actual[j] != want[j]) {
                                    printf("event %zu target %08x expected %08x\n", j, actual[j][0], want[j][0]);
                                    for (int k = 0; k < 35; k++)
                                        if (actual[j][k] != want[j][k])
                                            printf("field %d %x/%x\n", k, actual[j][k], want[j][k]);
                                    break;
                                }
                            return 1;
                        }
                        count++;
                    }
    printf("%u complete flows match external calls, registers, flags, RAM and process return\n", count);
    return 0;
}
