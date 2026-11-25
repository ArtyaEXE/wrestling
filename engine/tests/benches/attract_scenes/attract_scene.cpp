#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_attract_scenes(const native::SymbolLookup &, std::string &);
}
int check_attract_scene()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto draw = sym("DO_SET_IMAGES"), slide = sym("MOVE_BACK_OFF_SCREEN"), code = sym("ck_octopus2");
    const auto sl = sym("PRCSLP"), loop = sym("PRCLSP"), die = sym("SUCIDE"), img = sym("set_images"),
               bg = sym("BGND_UD1");
    const auto table = sym("butn_lst");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {draw, slide, code})
        for (unsigned pattern : {0u, 1u, 2u, 3u, 4u})
            for (unsigned coordinate : {0u, 0x10000u, 0xffff0000u, 0x7fff8000u})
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
                    gsp_wr(&c, sym("WORLDTLX"), 32, coordinate);
                    gsp_wr(&c, sym("WORLDTLY"), 32, coordinate + 0x10000);
                    c.r[11] = pattern == 4 ? 1 : 0;
                    gsp_wr(&c, sym("_switch_addr"), 32, 0x01231000);
                    gsp_wr(&c, sym("octopus2"), 16, 0);
                    std::vector<uint32_t> presses = {0xffff};
                    for (unsigned i = 0; i < 12; i++) {
                        if (i == 4 && pattern == 2) {
                            presses.push_back(0xff01);
                            presses.push_back(0xffff);
                        }
                        const auto word = gsp_rd(&c, table + i * 16, 16);
                        presses.push_back(word);
                        if (pattern == 1) presses.push_back(word);
                        if (pattern != 3) presses.push_back(0xffff);
                    }
                    if (pattern == 2) {
                        for (unsigned i = 0; i < 12; i++) {
                            presses.push_back(gsp_rd(&c, table + i * 16, 16));
                            presses.push_back(0xffff);
                        }
                    }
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
                            if (c.pc == loop) {
                                if (++ticks == 4) return true;
                                c.pc = c.r[7];
                                continue;
                            }
                            if (c.pc == sl) {
                                if (ticks == presses.size()) return true;
                                gsp_wr(&c, 0x01231000u, 16, presses[ticks++]);
                            } else if (c.pc != img && c.pc != bg)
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
                    if (!game::register_attract_scenes(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, pattern, coordinate, flags, m.ram == expected, actual.size(), want.size(),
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
