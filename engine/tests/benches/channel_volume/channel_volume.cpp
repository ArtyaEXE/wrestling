#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_channel_volume(const native::SymbolLookup &, std::string &);
}
int check_channel_volume()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto fade = sym("FADE_MASTER_VOL"), vol = sym("SET_LOWER_VOL");
    const auto sl = sym("PRCSLP"), adj = sym("GET_ADJ"), snd = sym("SNDSND"), die = sym("SUCIDE");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {fade, vol})
        for (unsigned level : {0u, 1u, 28u, 127u, 254u, 255u, 256u, 0xffffffffu, 0x80000000u})
            for (unsigned length : {0u, 1u, 2u, 7u})
                for (unsigned channel : {0u, 1u, 3u, 0xffffu})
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
                        c.r[8] = length;
                        c.r[11] = channel;
                        c.r[0] = level;
                        c.r[1] = channel;
                        c.pc = addr;
                        c.budget = 500000;
                        auto initial = c;
                        auto ram = m.ram;
                        auto run = [&](std::vector<State> &events) {
                            unsigned ticks = 0;
                            for (unsigned i = 0; i < 15000 && c.pc != kGspBack && !c.stop; i++) {
                                if (c.pc != snd && c.pc >= mod->start && c.pc < mod->end) {
                                    c.budget = 1;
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
                                if (c.pc == adj)
                                    c.r[0] = native::mov(&c, level);
                                else if (c.pc == sl) {
                                    if (!length && ++ticks == 4) return true;
                                } else if (c.pc != snd)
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
                        if (!game::register_channel_volume(sym, error)) return 2;
                        if (!run(actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || c.pc != wanted.pc ||
                            m.ram != expected || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                            gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                   "st=%x/%x\n",
                                   addr, level, length, channel, m.ram == expected, actual.size(), want.size(),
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
