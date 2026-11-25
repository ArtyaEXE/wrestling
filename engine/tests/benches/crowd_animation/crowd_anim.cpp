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
int check_crowd_anim()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto apply = sym("ANIBOBJ_B"), loop = sym("ANIM_CROWD"), setup = sym("setup_back_anim");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= apply && apply < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sleep = sym("PRCSLP"), animate = sym("animate_back"), errorlog = sym("ERRORLOG");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {apply, loop, setup})
        for (auto control : {0u, 0x3fu, 0x40u, 0x8080u, 0x7fbfu, 0xffffu})
            for (unsigned index = 0; index < 4; index++)
                for (unsigned pattern = 0; pattern < 4; pattern++)
                    for (unsigned flags : {0x30u, 0xf0000030u}) {
                        const uint32_t images[] = {sym("D2ST2B03"), sym("FLASH1"), 0x077ffff0u, 0u};
                        auto pic = images[index];
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0x55);
                        for (int r = 0; r < 32; r++)
                            c.r[r] = 0x98765u + r * 17u;
                        c.r[12] = 0x01270000;
                        c.r[15] = 0x01278000;
                        gsp_set_st(&c, flags);
                        gsp_wr(&c, c.r[12], 32, kGspBack);
                        gsp_wr(&c, c.r[15], 32, kGspBack);
                        c.r[0] = pic;
                        c.r[8] = 0x01220000;
                        c.r[13] = 0x01210000;
                        gsp_wr(&c, c.r[8] + 0xf0, 16, control);
                        gsp_wr(&c, c.r[8] + 0xe0, 16, control ^ 0xf00f);
                        c.pc = addr;
                        c.budget = 500000;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](std::vector<State> &events) {
                            unsigned step = 0;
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
                                if (c.pc == animate) {
                                    gsp_wr(&c, c.r[4] + 48, 32, pic);
                                    if (step++ >= 4) {
                                        c.n = 1;
                                        c.z = 1;
                                    } else {
                                        c.n = 0;
                                        c.z = (pattern >> ((step - 1) % 2)) & 1;
                                    }
                                } else if (c.pc != sleep && c.pc != errorlog) {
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
                        if (!game::register_crowd_animation(sym, error)) return 2;
                        if (!run(actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || m.ram != expected ||
                            std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                   "st=%x/%x\n",
                                   addr, control, index, pattern, m.ram == expected, actual.size(), want.size(),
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
