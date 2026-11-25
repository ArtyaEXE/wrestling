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
int check_rotating_text()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto rot = sym("ROTATE_TEXT"), scale = sym("WORK_OUT_LINE_Y_AND_SCALE"),
               place = sym("PUT_IN_SCALE_AND_YPOS"), collect = sym("FIND_ALL_TEXT");
    const auto sl = sym("PRCSLP"), del = sym("obj_del1c"), die = sym("SUCIDE");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {rot, scale, place, collect})
        for (unsigned angle : {0u, 1u, 23u, 89u, 90u, 91u, 178u, 179u, 180u})
            for (unsigned n : {0u, 1u, 3u})
                for (unsigned side : {0u, 1u, 2u, 3u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[12] = 0x01270000;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, 0xf0000030);
                    gsp_wr(&c, c.r[12], 32, kGspBack);
                    gsp_wr(&c, c.r[15], 32, kGspBack);
                    c.r[9] = angle;
                    c.r[10] = 0x4d2;
                    c.r[13] = 0x01230000;
                    c.r[1] = 123;
                    c.r[3] = 0xb00;
                    const unsigned scales[4] = {0u, 1u, 0x100u, 0xffffffffu};
                    c.r[4] = scales[side];
                    const unsigned base = 0x01241000, list = c.r[13] + 0x120;
                    gsp_wr(&c, sym("OBJLST"), 32, n ? base : 0);
                    for (unsigned i = 0; i < n; i++) {
                        auto object = base + i * 0x800;
                        gsp_wr(&c, object, 32, i + 1 < n ? object + 0x800 : 0);
                        gsp_wr(&c, object + 0x190, 16, side == 0 || side == i + 1 ? 0x4d2 : 0x991);
                        gsp_wr(&c, object + 0x90, 16, side == i ? 150 : 220 + i);
                        gsp_wr(&c, object + 0x210, 16, side == i ? 0x8042 : 50 + i);
                        gsp_wr(&c, list + 32 * i, 32, object);
                    }
                    gsp_wr(&c, list + n * 32, 32, 0);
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
                            if (c.pc != sl && c.pc != del) return false;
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
                    if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                        m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                        gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, angle, n, side, m.ram == expected, actual.size(), want.size(), gsp_get_st(&c),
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
