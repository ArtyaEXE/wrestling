#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_cabinet_input(const native::SymbolLookup &, std::string &);
}
int check_cabinet_input()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto queue = sym("switch_unstack"), pending = 0xff81d360u, coin = sym("COIN_LOOP"),
               p1 = sym("plyr_strtb1"), p2 = sym("plyr_strtb2");
    const auto sl = sym("PRCSLP"), allocate = sym("GETPRC"), die = sym("SUCIDE"), credit = 0xff904bd0u,
               join = 0xff81dcb0u;
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {queue, pending, coin, p1, p2})
        for (unsigned state : {0u, 5u, 6u, 0xffffu})
            for (unsigned status : {0u, 1u, 2u, 3u})
                for (unsigned mode : {0u, 1u, 2u, 3u}) {
                    if (addr == pending && !mode) continue;
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[12] = 0x01270000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, 0xf0000030);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    c.r[10] = 0x01242000;
                    c.r[11] = 1;
                    gsp_wr(&c, sym("GAMSTATE"), 16, state);
                    gsp_wr(&c, sym("PSTATUS"), 16, status);
                    const auto end = sym("swstacktop");
                    c.r[3] = end - 16 * (mode ? 8 : 0);
                    gsp_wr(&c, sym("swstack_p"), 32, c.r[3]);
                    for (unsigned i = 0; i < (mode ? 8u : 0u); i++)
                        gsp_wr(&c, c.r[3] + 16 * i, 16, 0xffe0u + ((state + status + i * 3) & 31));
                    gsp_wr(&c, sym("FREE"), 32, (mode == 1) ? 0 : 0x01240000);
                    c.pc = addr;
                    c.budget = 500000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        unsigned ticks = 0;
                        for (unsigned i = 0; i < 15000 && c.pc != kGspBack && !c.stop; i++) {
                            if (c.pc == credit || c.pc == join || c.pc == die) return true;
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
                            if (c.pc == allocate) {
                                if (mode == 2) gsp_wr(&c, sym("FREE"), 32, 0);
                                c.r[13] = 0x01250000;
                            } else if (c.pc == sl) {
                                if (++ticks == 7) return true;
                                const unsigned timer = (ticks < 4) ? (mode == 0   ? 0
                                                                      : mode == 1 ? 1
                                                                      : mode == 2 ? 0x7f
                                                                                  : 0x80)
                                                                   : (status == 1 ? 0xff : 0);
                                gsp_wr(&c, c.r[10], 8, timer);
                            } else
                                return false;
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
                    if (!game::register_cabinet_input(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                        m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, state, status, mode, m.ram == expected, actual.size(), want.size(),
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
