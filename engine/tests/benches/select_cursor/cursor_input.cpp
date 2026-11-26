#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_select_cursor(const native::SymbolLookup &, std::string &);
}
int check_cursor_input()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    auto blank = c;
    auto loop = sym("__blk260#waitloop"), sleep = sym("PRCSLP"), get = sym("GETPRC"), start = sym("get_start_cur"),
         held = sym("get_stick_val_cur"), buttons = sym("get_but_val_down"), stick = sym("get_stick_val_down");
    const uint32_t ends[] = {0xff971670u, 0xff971f20u, 0xff9727f0u, 0xff971d60u,
                             0xff971de0u, 0xff971e60u, 0xff971ec0u};
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= loop && loop < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    for (unsigned mode = 0; mode < 18; mode++)
        for (unsigned player : {0u, 1u})
            for (unsigned delay : {0u, 1u, 3u})
                for (unsigned counter : {0u, 1u, 8u, 0xffffu})
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        gsp_set_st(&c, flags);
                        for (int i = 0; i < 32; i++)
                            c.r[i] = 0x1234500u + i * 127;
                        c.r[15] = 0x01278000;
                        gsp_push(&c, kGspBack);
                        c.r[12] = 0x01272000;
                        c.r[9] = 0x01234000;
                        c.r[11] = mode % 8;
                        c.r[10] = player;
                        c.r[13] = 0x01230000;
                        c.r[6] = delay;
                        c.r[7] = 5;
                        gsp_wr(&c, c.r[13] + 0x100, 32, 0x01235000);
                        gsp_wr(&c, c.r[13] + 0x120, 32, 0x01236000);
                        gsp_wr(&c, c.r[13] + 0x2f0, 16, counter);
                        gsp_wr(&c, c.r[13] + 0x160, 16, mode == 0 ? 2 : 0xffff);
                        gsp_wr(&c, c.r[9] + 0x40, 16, mode == 4 ? 0xff : c.r[11]);
                        gsp_wr(&c, sym("kp_p1cursor"), 32, 0x01237000);
                        gsp_wr(&c, 0x01237060, 16, player ? c.r[11] : 0xffff);
                        gsp_wr(&c, sym("time_out"), 16, mode == 1);
                        gsp_wr(&c, sym("are_we_waiting_f"), 16, mode == 5 ? 3 : mode == 6 ? 0xffff : 0);
                        c.pc = loop;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](std::vector<State> &events) {
                            unsigned ticks = 0;
                            for (unsigned i = 0; i < 1200 && !c.stop; i++) {
                                if (std::find(std::begin(ends), std::end(ends), c.pc) != std::end(ends))
                                    return true;
                                if (c.pc >= mod->start && c.pc < mod->end) {
                                    c.budget = 1;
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
                                    if (++ticks == 4) return true;
                                    c.r[6] = 0xcafe;
                                    c.r[7] = 0xbeef;
                                } else if (c.pc == get) {
                                    c.r[9] = 0x98765000;
                                    c.r[1] = 0x200;
                                    c.r[7] = 0;
                                } else if (c.pc == start)
                                    c.r[0] = native::mov(&c, (mode >= 2 && mode <= 4) ? 1 : 0);
                                else if (c.pc == held)
                                    c.r[0] = native::mov(&c, mode == 2 ? 2 : 1);
                                else if (c.pc == buttons)
                                    c.r[0] = native::mov(&c, (mode >= 5 && mode <= 7) ? 4 : 0);
                                else if (c.pc == stick) {
                                    const unsigned directions[] = {0, 1, 2, 4, 8, 3, 5, 12, 15, 0};
                                    c.r[0] = native::mov(&c, mode < 8 ? 0 : directions[mode - 8]);
                                } else
                                    return false;
                                c.pc = gsp_pop(&c);
                            }
                            return false;
                        };
                        std::vector<State> actual, want;
                        gsp_native_clear();
                        if (!run(want)) return 2;
                        auto wanted = c;
                        auto expected = m.ram;
                        c = initial;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        if (!game::register_select_cursor(sym, error) || !run(actual)) {
                            printf("run failed %s pc=%x\n", error.c_str(), c.pc);
                            return 2;
                        }
                        // Four local registers used by place_cursor lived below its return address.
                        const auto sp = (initial.r[15] - machine::kRamBase) / 8;
                        const bool same_ram = std::equal(m.ram.begin(), m.ram.begin() + sp - 20, expected.begin()) &&
                            std::equal(m.ram.begin() + sp - 4, m.ram.end(), expected.begin() + sp - 4);
                        if (!gsp_native_find(loop)->calls || actual != want || c.pc != wanted.pc ||
                            !same_ram || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                            gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x mode=%u player=%u delay=%u counter=%x RAM=%d events=%zu/%zu "
                                   "pc=%x/%x st=%x/%x\n",
                                   loop, mode, player, delay, counter, m.ram == expected, actual.size(),
                                   want.size(), c.pc, wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted));
                            for (size_t j = 0; j < std::min(actual.size(), want.size()); j++)
                                if (actual[j] != want[j]) {
                                    for (int k = 0; k < 35; k++)
                                        if (actual[j][k] != want[j][k])
                                            printf("event %zu field %d %x/%x\n", j, k, actual[j][k], want[j][k]);
                                    break;
                                }
                            return 1;
                        }
                        count++;
                    }
    printf("%u complete cursor input flows match\n", count);
    return 0;
}
