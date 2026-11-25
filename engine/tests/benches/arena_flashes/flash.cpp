#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_arena_flashes(const native::SymbolLookup &, std::string &);
}
int check_flash()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto normal = sym("START_FLASHES"), high = sym("START_HI_FLASHES"), series = sym("SET_GAME_FLASHES");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= series && series < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sleep = sym("PRCSLP"), prc = sym("GETPRC"), die = sym("SUCIDE"), percent = sym("RNDPER");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {normal, high, series})
        for (unsigned pos : {0x19bfffu, 0x19c000u, 0x19c001u})
            for (unsigned status : {1u, 3u})
                for (unsigned gate : {0u, 1u, 2u})
                    for (unsigned speed : {500u, 1000u})
                        for (unsigned opponents : {1u, 2u})
                            for (unsigned chance : {0u, 1u, 2u})
                                for (unsigned seed : {42u, 93u}) {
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
                                    wr("PSTATUS", 16, status);
                                    wr("WORLDTLY", 32, pos);
                                    wr("FLASH_FLAG", 16, gate == 1);
                                    wr("reduce_bog", 16, gate == 2);
                                    wr("NUM_OPPS", 16, opponents);
                                    c.r[8] = 5;
                                    c.r[9] = speed;
                                    c.pc = addr;
                                    c.budget = 500000;
                                    auto initial = c;
                                    auto ram = m.ram;
                                    auto run = [&](std::vector<State> &events) {
                                        m.hcount_seed = seed;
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
                                            if (c.pc == die) {
                                                c.pc = kGspBack;
                                                break;
                                            }
                                            if (c.pc == percent) {
                                                c.c = chance == 1;
                                                c.z = chance == 2;
                                            } else if (c.pc != prc && c.pc != sleep) {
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
                                    if (!game::register_arena_flashes(sym, error)) return 2;
                                    if (!run(actual)) return 2;
                                    if (!gsp_native_find(addr)->calls || actual != want ||
                                        hcount != m.hcount_seed || m.ram != expected ||
                                        std::memcmp(c.r, wanted.r, sizeof c.r) ||
                                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                                        printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d "
                                               "events=%zu/%zu final st=%x/%x\n",
                                               addr, status, gate, chance, m.ram == expected, actual.size(),
                                               want.size(), gsp_get_st(&c), gsp_get_st(&wanted));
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
    printf("%u complete flows match external calls, registers, flags, RAM and process return\n", count);
    return 0;
}
