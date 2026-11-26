#include "machine/machine.h"
#include "palette_calls.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_match_prompt(const native::SymbolLookup &, std::string &);
}
int check_palette_pair()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto hi = sym("palette_cycle"), flash = 0xff9b5590u;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= hi && hi < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sl = sym("PRCSLP"), pal = sym("pal_getf");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {hi, flash})
        for (unsigned size : {1u, 2u, 4u})
            for (unsigned shared : {0u, 1u})
                for (unsigned seed : {1u, 2u, 5u, 7u})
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
                        c.r[8] = 0x01230000;
                        c.r[9] = 0x01240000;
                        c.r[10] = c.r[8] + (size - 1) * 32;
                        c.r[11] = c.r[9];
                        for (unsigned i = 0; i < size; i++)
                            gsp_wr(&c, c.r[8] + 32 * i, 32, 0xff001000u + (i + 1) * seed * 16);
                        gsp_wr(&c, c.r[8] + 32 * size, 32, 0);
                        for (unsigned i = 0; i < 2; i++)
                            gsp_wr(&c, c.r[9] + 32 * i, 32, 0x01250000 + 0x800 * (shared ? 0 : i));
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
                                if (c.pc == pal) { prompt_bench::palette(&c); continue; }
                                State e{};
                                e[0] = c.pc;
                                e[1] = gsp_get_st(&c);
                                e[2] = gsp_rd(&c, c.r[15], 32);
                                std::copy_n(c.r, 32, e.begin() + 3);
                                events.push_back(e);
                                if (c.pc == sl) {
                                    if (++ticks > size * 2 + 1) return true;
                                    if (ticks == size) gsp_wr(&c, c.r[9] + 32, 32, 0x01253000);
                                } else {
                                    printf("unexpected target %08x\n", c.pc);
                                    return false;
                                }
                                c.pc = gsp_pop(&c);
                            }
                            return c.pc == kGspBack && !c.stop;
                        };
                        std::vector<State> actual, want;
                        gsp_native_clear();
                        prompt_bench::palette_calls.clear();
                        if (!run(want)) return 2;
                        const auto palettes = prompt_bench::palette_calls;
                        prompt_bench::palette_calls.clear();
                        auto expected = m.ram;
                        auto wanted = c;
                        std::copy(ram.begin(), ram.end(), m.ram.begin());
                        c = initial;
                        if (!game::register_match_prompt(sym, error)) return 2;
                        if (!gsp_native_register(pal, 1, prompt_bench::palette, "bench palette")) return 2;
                        if (!run(actual)) return 2;
                        if (!gsp_native_find(addr)->calls || actual != want || palettes != prompt_bench::palette_calls ||
                            !prompt_bench::same_ram(m.ram, expected, std::min(initial.r[15], c.r[15])) ||
                            std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                            printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                   "st=%x/%x\n",
                                   addr, size, shared, seed, m.ram == expected, actual.size(), want.size(),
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
