#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_select_navigation(const native::SymbolLookup &, std::string &);
}
int check_select_navigation()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    auto random = sym("RNDRNG0"), setup = sym("setup_message"), print = sym("print_string_C2");
    auto wait = sym("__blk260#waitloop"), adjust = sym("__blk260#adjust"), confirm = sym("__blk260#but_hit");
    const uint32_t step = 0xff971670u, begin = sym("__blk260#begin_random_select");
    const uint32_t entries[] = {step,
                                begin,
                                sym("__blk260#stick_up"),
                                sym("__blk260#stick_down"),
                                sym("__blk260#stick_left"),
                                sym("__blk260#stick_right")};
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= step && step < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    using State = std::array<unsigned, 35>;
    unsigned count = 0;
    for (auto addr : entries)
        for (unsigned slot = 0; slot < 8; slot++)
            for (unsigned dest : {0u, 1u, 2u, 4u, 7u})
                for (unsigned seed : {0u, 1u, 2u, 3u, 4u, 5u})
                    for (unsigned turns : {1u, 14u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        gsp_set_st(&c, seed & 1 ? 0xf0000030 : 0x30);
                        for (int i = 0; i < 32; i++)
                            c.r[i] = 0x1234500u + i * 127;
                        c.r[15] = 0x01278000;
                        gsp_push(&c, kGspBack);
                        c.r[13] = 0x01230000;
                        c.r[10] = seed & 1;
                        c.r[11] = slot;
                        c.r[7] = turns;
                        gsp_wr(&c, c.r[13] + 0x160, 16, dest);
                        c.pc = addr;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](bool native_run, std::vector<State> &events) {
                            unsigned draws = 0;
                            for (unsigned i = 0; i < 140 && !c.stop; i++) {
                                if (c.pc == wait || c.pc == adjust || c.pc == confirm) return true;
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
                                if (c.pc == random)
                                    c.r[0] = native::mov(&c, (seed + draws++ * 3 + dest) % (1 + c.r[0]));
                                else if (c.pc == print || c.pc == setup) {
                                    c.r[0] = native::mov(&c, 0x801000);
                                    c.r[2] = 0xa1;
                                    c.r[4] = 0x32;
                                } else
                                    return false;
                                c.pc = gsp_pop(&c);
                            }
                            return false;
                        };
                        std::vector<State> actual, want;
                        gsp_native_clear();
                        if (!run(false, want)) return 2;
                        auto wanted = c;
                        auto expected = m.ram;
                        c = initial;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        if (!game::register_select_navigation(sym, error) || !run(true, actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                            m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                            gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x slot=%u dest=%u seed=%u turns=%u RAM=%d events=%zu/%zu "
                                   "pc=%x/%x st=%x/%x\n",
                                   addr, slot, dest, seed, turns, m.ram == expected, actual.size(), want.size(),
                                   c.pc, wanted.pc, gsp_get_st(&c), gsp_get_st(&wanted));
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
    printf("%u complete manual and random grid moves match original\n", count);
    return 0;
}
