#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_credit_screen(const native::SymbolLookup &, std::string &);
}
int check_credit_screen()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto sl = sym("PRCSLP"), btn = sym("get_all_buttons_cur2"), sound = sym("triple_sound");
    const auto shut = sym("display_blank"), wipe = sym("WIPEOUT"), get = sym("GETPRC"), die = sym("SUCIDE");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {0xff906d50u, 0xff906ea0u, 0xff906d70u, 0xff906ec0u, sym("KILL_CRD"), sym("KILL_CRD2")})
        for (unsigned mode : {0u, 1u, 0xffffffffu})
            for (unsigned push : {0u, 1u, 2u, 211u, 212u, 213u, 741u, 742u})
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[12] = 0x01270000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, flags);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    c.r[10] = mode;
                    c.r[11] = 2;
                    c.pc = addr;
                    c.budget = 500000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        unsigned ticks = 0;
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
                            if (c.pc == die) return true;
                            if (c.pc == btn)
                                c.r[0] = native::mov(&c, (++ticks == push) ? 0x8000 : 0);
                            else if (c.pc != sl && c.pc != sound && c.pc != shut && c.pc != wipe && c.pc != get)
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
                    if (!game::register_credit_screen(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                        m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, mode, push, flags, m.ram == expected, actual.size(), want.size(), gsp_get_st(&c),
                            gsp_get_st(&wanted));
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
