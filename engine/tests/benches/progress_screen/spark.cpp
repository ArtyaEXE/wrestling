#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_ladder(const native::SymbolLookup &, std::string &);
}
int check_spark()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto open = sym("OPEN_PROGRESS_SCREEN"), close = sym("CLOSE_PROGRESS_SCREEN"),
               reset = sym("RESETUP_PROGRESS");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= open && open < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto prc = sym("GETPRC"), sleep = sym("PRCSLP"), pal = sym("pal_getf"), snd = sym("triple_sound"),
               buttons = sym("get_all_buttons_cur2"), rng = sym("RNDRNG0");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    const auto addr = sym("CREATE_BITS");
    for (unsigned status = 0; status < 14; status++)
        for (unsigned button : {0u, 1u, 2u})
            for (unsigned ticks : {0u, 1u})
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[12] = 0x01270000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, flags);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    for (unsigned i = 0; i < 26; i++)
                        gsp_wr(&c, sym("PAL_BLOC_START") + 64 * i, 32, ticks ? 0x53000100u + i * 32 : 0);
                    c.pc = addr;
                    c.budget = 500000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        unsigned allocated = 0, random = 17;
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
                            if (c.pc == prc)
                                c.r[0] = native::mov(&c, 0x01200000u + (allocated++) * 0x400);
                            else if (c.pc == buttons)
                                c.r[0] = native::mov(&c, button);
                            else if (c.pc == pal)
                                c.r[0] = native::mov(&c, (c.r[0] >> 5) & 0xfff);
                            else if (c.pc == rng) {
                                auto bound = c.r[0];
                                random = random * 1664525u + 1013904223u;
                                c.r[0] = native::mov(&c, bound == 13   ? status
                                                         : button == 0 ? 0
                                                         : button == 1 ? bound
                                                                       : random % (bound + 1));
                            } else if (c.pc != sleep && c.pc != snd) {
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
                    if (!game::register_ladder(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, status, button, ticks, m.ram == expected, actual.size(), want.size(),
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
