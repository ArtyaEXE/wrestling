#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_select_messages(const native::SymbolLookup &, std::string &);
}
int check_select_join()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto credit = sym("CR_STRTP"), image = sym("civanic"), sl = sym("PRCSLP"), status = sym("PSTATUS"),
               entry = sym("__blk260#enough_money"), blink = sym("__blk260#blink");
    using Event = std::array<unsigned, 35>;
    unsigned count = 0;
    for (auto addr : {entry, blink, 0xff96f5d0u, 0xff96f730u, 0xff96f750u})
        for (unsigned counter : {0xffffu, 0u, 1u, 2u, 22u, 0x8000u})
            for (unsigned player : {0u, 1u, 31u, 33u})
                for (unsigned mode : {0u, 1u, 2u, 3u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, (mode & 1) ? 0xf0000030 : 0x30);
                    gsp_push(&c, kGspBack);
                    c.r[10] = player;
                    c.r[8] = 0x01230000;
                    c.r[13] = 0x01240000;
                    gsp_wr(&c, c.r[13] + 0x140, 32, c.r[8]);
                    gsp_wr(&c, c.r[13] + 0x2f0, 16, counter);
                    gsp_wr(&c, c.r[8] + 0x90, 16, mode & 1 ? 0x1000 : 0x8000);
                    gsp_wr(&c, status, 16, mode & 2 ? 3 : 0);
                    c.pc = addr;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<Event> &events) {
                        unsigned tick = 0;
                        for (unsigned i = 0; i < 1300 && !c.stop; i++) {
                            if (c.pc == 0xff96f7a0u || c.pc == kGspBack) return true;
                            if (c.pc >= mod->start && c.pc < mod->end) {
                                c.budget = 1;
                                mod->fn(&c);
                                continue;
                            }
                            Event e{};
                            e[0] = c.pc;
                            e[1] = gsp_get_st(&c);
                            e[2] = gsp_rd(&c, c.r[15], 32);
                            std::copy_n(c.r, 32, e.begin() + 3);
                            events.push_back(e);
                            if (c.pc == credit)
                                c.c = (mode + tick) & 1;
                            else if (c.pc == sl) {
                                if (++tick == 4) return true;
                                if (tick == 2) gsp_wr(&c, status, 16, 1u << (player & 1));
                            } else if (c.pc != image)
                                return false;
                            c.pc = gsp_pop(&c);
                        }
                        return false;
                    };
                    std::vector<Event> actual, want;
                    gsp_native_clear();
                    if (!run(want)) return 2;
                    auto expected = m.ram;
                    auto wanted = c;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    if (!game::register_select_messages(sym, error) || !run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                        c.pc != wanted.pc || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf("mismatch addr=%x counter=%x player=%u mode=%u RAM=%d events=%zu/%zu st=%x/%x\n",
                               addr, counter, player, mode, m.ram == expected, actual.size(), want.size(),
                               gsp_get_st(&c), gsp_get_st(&wanted));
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
    printf("%u complete select join flows match original\n", count);
    return 0;
}
