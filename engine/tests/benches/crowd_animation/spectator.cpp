#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_crowd_animation(const native::SymbolLookup &, std::string &);
}
int check_spectator()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto start = sym("DO_JASON_CROWD");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= start && start < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sleep = sym("PRCSLP"), anim = sym("animate_back"), rng = sym("RNDRNG0"), prc = sym("GETPRC");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {start, sym("DO_JASON_CROWD_MOVE"), sym("DO_TONY_CROWD"), sym("DO_TONY_CROWD_MOVE"),
                      sym("DO_VOGEL_CROWD"), sym("DO_VOGEL_CROWD_MOVE")})
        for (unsigned gate : {0u, 1u})
            for (unsigned status : {4u, 9u})
                for (unsigned y : {0u, 1u, 0x7ffeu, 0x7fffu, 0xfffeu, 0xffffu})
                    for (unsigned delay : {0u, 40u, 80u}) {
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x98765u + r * 17u;
                        c.r[12] = 0x01270000;
                        c.r[15] = 0x01278000;
                        gsp_set_st(&c, 0xf0000030u);
                        gsp_wr(&c, c.r[12], 32, kGspBack);
                        gsp_wr(&c, c.r[15], 32, kGspBack);
                        auto wr = [&](const char *n, unsigned width, uint32_t value) {
                            gsp_wr(&c, sym(n), width, value);
                        };
                        wr("GAMSTATE", 16, status);
                        wr("reduce_bog", 16, gate);
                        wr("dirqcnt", 16, y);
                        c.r[0] = c.r[8] = 0x01240000;
                        c.r[13] = 0x01220000;
                        gsp_wr(&c, c.r[8] + 0xb0, 16, y);
                        c.pc = addr;
                        c.budget = 500000;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](std::vector<State> &events) {
                            unsigned random_calls = 0, steps = 0;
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
                                if (c.pc == rng) {
                                    if (random_calls++ == 2) {
                                        c.pc = kGspBack;
                                        break;
                                    }
                                    c.r[0] = native::mov(&c, delay);
                                } else if (c.pc == anim) {
                                    c.n = ++steps % 3 == 0;
                                    c.z = 1;
                                    gsp_wr(&c, c.r[4] + 48, 32, sym("flash1"));
                                } else if (c.pc == sleep) {
                                    gsp_wr(&c, sym("dirqcnt"), 16, gsp_rd(&c, sym("dirqcnt"), 16) + gate);
                                } else if (c.pc != prc) {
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
                        auto hcount = m.hcount_seed;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = initial;
                        if (!game::register_crowd_animation(sym, error)) return 2;
                        // The shared animation has its own real-process comparison. Run its original
                        // wake here so this spectator-only driver can supply scripted external calls.
                        gsp_native_find(sym("PROGRESS::ANIM_CROWD.wake"))->fn = [](gsp_t *) { return 0; };
                        if (!run(actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || hcount != m.hcount_seed ||
                            m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                            gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                   "st=%x/%x\n",
                                   addr, status, gate, y, m.ram == expected, actual.size(), want.size(),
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
