#include "machine/machine.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_ladder_scroll(const native::SymbolLookup &, std::string &);
}
int check_temp_wrestler()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto runner = sym("RUNNING_MAN"), defeated = sym("DEAD_BODIES");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= runner && runner < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sleep = sym("PRCLSP"), legs = sym("change_anim1a"), torso = sym("change_anim2a"),
               buttons = sym("get_all_buttons_cur2");
    const auto animate = sym("animate_wrestler"), move = sym("wrestler_veladd");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (unsigned n : {1u, 2u, 3u})
        for (unsigned slot = 0; slot < 7; slot++)
            for (unsigned button : {0u, 1u, 5u})
                for (unsigned speed : {0u, 0x40000u, 0xfffc0000u, 0x80000000u})
                    for (unsigned flags : {0x30u, 0xf0000030u})
                        for (unsigned roster : {0u, 7u, 8u}) {
                            const bool dead = slot >= 4;
                            if ((dead && slot - 3 > n) || (!dead && slot > n)) continue;
                            auto addr = sym("CREATE_TEMP_WRESTLER");
                            c = blank;
                            std::fill(m.ram.begin(), m.ram.end(), 0x55);
                            for (int r = 0; r < 32; r++)
                                c.r[r] = 0x98765u + r * 17u;
                            c.r[12] = 0x01270000;
                            c.r[15] = 0x01278000;
                            gsp_set_st(&c, flags);
                            gsp_wr(&c, c.r[12], 32, kGspBack);
                            gsp_wr(&c, c.r[15], 32, kGspBack);
                            c.r[13] = 0x01260000;
                            c.r[8] = slot ? 2 : 1;
                            c.r[9] = slot & 1;
                            c.r[10] = slot;
                            c.r[11] = roster;
                            gsp_wr(&c, c.r[13] + eq::plyr::PLYRNUM, 16, slot);
                            gsp_wr(&c, c.r[13] + eq::plyr::WRESTLERNUM, 16, slot + 1);
                            gsp_wr(&c, sym("NUM_OPPS"), 16, dead ? 1 : n);
                            gsp_wr(&c, sym("NUM_OLD_OPPS"), 16, dead ? n : 1);
                            gsp_wr(&c, sym("PCNT"), 16, 0xfeed);
                            gsp_wr(&c, sym("TEMP_SPEED"), 32, speed);
                            c.pc = addr;
                            c.budget = 500000;
                            auto initial = c;
                            auto ram = m.ram;
                            auto run = [&](std::vector<State> &events) {
                                unsigned ticks = 0, bodies = 0;
                                for (unsigned i = 0; i < 15000 && c.pc != kGspBack && !c.stop; i++) {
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
                                    if (c.pc == sleep) {
                                        if (++ticks == 4) {
                                            c.pc = kGspBack;
                                            break;
                                        }
                                        gsp_wr(&c, sym("TEMP_SPEED"), 32, speed);
                                        c.pc = c.r[7];
                                        continue;
                                    }
                                    if (c.pc == sym("set_process_ptr"))
                                        gsp_wr(&c, sym("process_ptrs") + 32 * c.r[1], 32, c.r[13]);
                                    else if (c.pc == sym("BEGINOBJP")) {
                                        c.r[8] = 0x01210000 + (++bodies) * 0x800;
                                        gsp_wr(&c, c.r[8] + eq::display::OPAL, 16, 0x3b00 + bodies);
                                        c.r[GSP_B(0)] = 0x00101010;
                                        c.r[0] = native::mov(&c, c.r[8]);
                                    } else if (c.pc == sym("pal_getf"))
                                        c.r[0] = native::mov(&c, 0xbe00);
                                    else if (c.pc == buttons)
                                        c.r[0] = native::mov(&c, (button >> ticks) & 1);
                                    else if (c.pc != legs && c.pc != torso && c.pc != move && c.pc != animate) {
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
                            if (!game::register_ladder_scroll(sym, error)) return 2;
                            // Keep the external animation stubs used by this object-allocation test.
                            gsp_native_find(sym("start_them_doing_stuff"))->fn = [](gsp_t *) { return 0; };
                            if (!run(actual)) return 2;
                            if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                                std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                                printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                       "st=%x/%x\n",
                                       addr, slot, button, n, m.ram == expected, actual.size(), want.size(),
                                       gsp_get_st(&c), gsp_get_st(&wanted));
                                for (size_t j = 0; j < std::min(actual.size(), want.size()); j++)
                                    if (actual[j] != want[j]) {
                                        printf("event %zu target %08x expected %08x\n", j, actual[j][0],
                                               want[j][0]);
                                        for (int k = 0; k < 35; k++)
                                            if (actual[j][k] != want[j][k])
                                                printf("field %d %x/%x\n", k, actual[j][k], want[j][k]);
                                        break;
                                    }
                                return 1;
                            }
                            count++;
                        }
    for (unsigned high : {0u, 0x12345600u, 0xfffffe00u})
        for (unsigned low = 0; low < 256; low++) {
            c = blank;
            c.r[15] = 0x01278000;
            gsp_set_st(&c, 0xf0000030u);
            gsp_wr(&c, c.r[15], 32, kGspBack);
            c.pc = sym("SORT_OUT_WRESTLER_NUM");
            c.r[4] = high | low;
            c.budget = 10000;
            auto init = c;
            gsp_native_clear();
            mod->fn(&c);
            auto expect = c;
            c = init;
            if (!game::register_ladder_scroll(sym, error)) return 2;
            mod->fn(&c);
            if (!gsp_native_find(init.pc)->calls || c.pc != expect.pc || std::memcmp(c.r, expect.r, sizeof c.r) ||
                gsp_get_st(&c) != gsp_get_st(&expect)) {
                printf("mismatch addr=%x roster=%x\n", init.pc, init.r[4]);
                return 1;
            }
        }
    puts("768 roster-index tests match");
    printf("%u complete flows match external calls, registers, flags, RAM and fourth sleep\n", count);
    return 0;
}
