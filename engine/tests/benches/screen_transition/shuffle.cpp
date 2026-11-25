#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_screen_transition(const native::SymbolLookup &, std::string &);
}
int check_shuffle()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto hi = sym("RANDOMIZE_TABLES"), flash = sym("RAND_NEXT_POINT");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= hi && hi < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto rng = sym("RNDRNG0");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {hi, flash})
        for (unsigned distribution : {0u, 1u, 2u, 3u})
            for (unsigned remaining : {1u, 2u, 17u, 1279u})
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    if (addr == hi && remaining != 1279) continue;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[12] = 0x01270000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, flags);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    c.r[2] = remaining;
                    c.r[3] = 0x01230000;
                    for (unsigned i = 0; i < 1280; i++)
                        gsp_wr(&c, c.r[3] + 32 * i, 32, (i * 0x9e3779b9u) ^ 0xa5a5a5a5u);
                    c.pc = addr;
                    c.budget = 500000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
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
                            if (c.pc != rng) return false;
                            const auto bound = c.r[0];
                            c.r[0] = native::mov(&c, distribution == 0   ? 0u
                                                     : distribution == 1 ? bound
                                                     : distribution == 2 ? bound / 2
                                                                         : ((bound * 197u + 51u) % (bound + 1)));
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
                    if (!game::register_screen_transition(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, distribution, remaining, flags, m.ram == expected, actual.size(), want.size(),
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
