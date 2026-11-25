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
int check_camera_flash()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto game = sym("RANDOM_GAME_FLASHES"), ladder = sym("RANDOM_FLASHES");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= game && game < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sleep = sym("PRCSLP"), anim = sym("animate_back"), die = sym("SUCIDE"), percent = sym("RNDPER"),
               draw = sym("BEGINOBJW");
    const auto rng = sym("RNDRNG0"), remove = sym("DELOBJA8"), sound = sym("triple_sound");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {game, ladder})
        for (unsigned world_x : {999u, 1000u, 1088u, 1089u})
            for (unsigned y : {0xffffffffu, 0u, 8u})
                for (unsigned status : {3u, 4u})
                    for (unsigned gate : {0u, 1u, 2u})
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
                            wr("WORLDTLY", 32, 2u << 16);
                            wr("WORLDTLX", 32, (world_x - 30u) << 16);
                            wr("GAMSTATE", 16, status);
                            c.r[13] = 0x01220000;
                            c.pc = addr;
                            c.budget = 500000;
                            auto initial = c;
                            auto ram = m.ram;
                            auto run = [&](std::vector<State> &events) {
                                m.hcount_seed = seed;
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
                                    if (c.pc == die) {
                                        c.pc = kGspBack;
                                        break;
                                    }
                                    if (c.pc == percent) {
                                        c.c = gate == 1;
                                        c.z = gate == 2;
                                    } else if (c.pc == rng) {
                                        unsigned turn = random_calls++;
                                        c.r[0] = native::mov(&c, turn == 0 ? y : turn == 1 ? 30u : 2u);
                                    } else if (c.pc == draw)
                                        c.r[8] = 0x01235000;
                                    else if (c.pc == anim) {
                                        c.n = steps++ > 1;
                                        c.z = 1;
                                        gsp_wr(&c, c.r[4] + 48, 32, sym("FLASH1"));
                                    } else if (c.pc != remove && c.pc != sleep && c.pc != sound) {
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
                            if (!gsp_native_find(addr)->calls || actual != want || hcount != m.hcount_seed ||
                                m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                                gsp_get_st(&c) != gsp_get_st(&wanted)) {
                                printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                       "st=%x/%x\n",
                                       addr, status, gate, world_x, m.ram == expected, actual.size(), want.size(),
                                       gsp_get_st(&c), gsp_get_st(&wanted));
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
