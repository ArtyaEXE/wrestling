#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_selection_wait(const native::SymbolLookup &, std::string &);
}
int check_selection_wait()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto first = sym("are_we_waiting3"), last = sym("are_we_waiting2"), exists = sym("EXISTP"),
         cycle = sym("do_that_cycle"), sl = sym("PRCSLP");
    auto active = sym("active_flag"), old = sym("OLD_PSTATUS"), waiting = sym("are_we_waiting_f"),
         blow = sym("blow_out");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {sym("waitloop"), 0xff96c890u, 0xff96c8f0u, 0xff96c970u, first, last})
        for (unsigned mode = 0; mode < 8; mode++)
            for (unsigned delay : {0u, 1u, 2u, 30u, 0xffffu})
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    gsp_set_st(&c, flags);
                    for (int i = 0; i < 32; i++)
                        c.r[i] = 0x1234500u + i * 127;
                    c.r[15] = 0x01278000;
                    gsp_push(&c, kGspBack);
                    c.r[12] = 0x01272000;
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    c.r[8] = delay;
                    c.r[10] = mode % 2;
                    c.pc = addr;
                    gsp_wr(&c, active, 16, mode & 1);
                    gsp_wr(&c, old, 16, mode & 2);
                    gsp_wr(&c, blow, 16, mode & 4);
                    gsp_wr(&c, waiting, 16, delay);
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        unsigned tick = 0, probes = 0;
                        for (unsigned i = 0; i < 1800 && !c.stop; i++) {
                            if (c.pc == kGspBack || c.pc == first + 0x270 || c.pc == last + 0x270) return true;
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
                            if (c.pc == sl) {
                                if (++tick == 45) return true;
                                if (tick == 2) {
                                    gsp_wr(&c, active, 16, 0);
                                    gsp_wr(&c, old, 16, 0);
                                }
                                if (mode == 3 && tick == 6) gsp_wr(&c, active, 16, 1);
                                if (mode == 3 && tick == 9) gsp_wr(&c, active, 16, 0);
                            } else if (c.pc == exists) {
                                bool found = c.r[0] == 0x110
                                                 ? (mode & 1) && tick < 3
                                                 : (mode != 0 && tick < 3 && ((mode & 2) == 0 || probes % 3 != 2));
                                // A different queried ID must be visible regardless of the simulated response.
                                c.r[14] = native::mov(&c, found ? 0x01210000 : 0);
                                probes++;
                            } else if (c.pc == cycle) {
                                c.r[8] = 0xa;
                                c.r[9] = 0xb;
                                c.r[10] = 0xc;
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
                    if (!game::register_selection_wait(sym, error) || !run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                        m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x mode=%u delay=%u flags=%x RAM=%d events=%zu/%zu pc=%x/%x st=%x/%x\n",
                            addr, mode, delay, flags, m.ram == expected, actual.size(), want.size(), c.pc,
                            wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted));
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
    printf("%u selection and high-score wait flows match\n", count);
    return 0;
}
