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
int check_box()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto hi = 0xff9b68d0u, flash = 0xff9b6bd0u;
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= hi && hi < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sl = sym("PRCSLP"), pal = sym("pal_getf");
    const auto snd = sym("triple_sound"), bg = sym("BGND_UD1"), btn = sym("get_all_buttons_cur"),
               stick = sym("get_all_sticks_cur");
    const auto playerbtn = sym("get_but_val_cur"), audio = sym("AUD1");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {hi, flash})
        for (unsigned choice : {0u, 1u})
            for (unsigned kind : {0u, 1u})
                for (unsigned input : {0u, 1u, 2u, 3u, 4u})
                    for (unsigned y : {0u, 227u << 16, 228u << 16, (228u << 16) - 1, 0xfff00000u, 0x7fff0100u})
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
                            c.r[9] = choice;
                            c.r[10] = 1 - choice;
                            c.r[11] = 2;
                            gsp_wr(&c, sym("WORLDTLY"), 32, y);
                            gsp_wr(&c, sym("question_type"), 16, kind);
                            for (unsigned i = 0; i < 4; i++)
                                gsp_wr(&c, sym("pcurs_obj") + 32 * i, 32, 0x01240000 + 0x800 * i);
                            for (unsigned i = 0; i < 12; i++) {
                                const uint32_t sprite = 0x01230000 + i * 0x800;
                                gsp_wr(&c, sym("sel_objects") + 32 * i, 32, sprite);
                                gsp_wr(&c, sprite + 0xf0, 16, 0x82);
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
                                    if (c.pc == pal) { prompt_bench::palette(&c); continue; }
                                    if (c.pc == snd) { prompt_bench::sound<false>(&c); continue; }
                                    State e{};
                                    e[0] = c.pc;
                                    e[1] = gsp_get_st(&c);
                                    e[2] = gsp_rd(&c, c.r[15], 32);
                                    std::copy_n(c.r, 32, e.begin() + 3);
                                    events.push_back(e);
                                    if (c.pc == audio || c.pc == playerbtn)
                                        return true;
                                    else if (c.pc == sl) {
                                        ++ticks;
                                    } else if (c.pc == btn) {
                                        c.r[0] = native::mov(&c, input && ticks > 3 ? 2 : 0);
                                    } else if (c.pc == stick) {
                                        c.r[0] = native::mov(&c, input);
                                    } else if (c.pc != snd && c.pc != bg) {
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
                            prompt_bench::sounds.clear();
                            if (!run(want)) return 2;
                            const auto sounds = prompt_bench::sounds;
                            prompt_bench::sounds.clear();
                            const auto palettes = prompt_bench::palette_calls;
                            prompt_bench::palette_calls.clear();
                            auto expected = m.ram;
                            auto wanted = c;
                            std::copy(ram.begin(), ram.end(), m.ram.begin());
                            c = initial;
                            if (!game::register_match_prompt(sym, error)) return 2;
                            if (!gsp_native_register(pal, 1, prompt_bench::palette, "bench palette")) return 2;
                            if (!gsp_native_register(snd, 1, prompt_bench::sound<false>, "bench sound")) return 2;
                            if (!run(actual)) return 2;
                            if (!gsp_native_find(addr)->calls || actual != want || sounds != prompt_bench::sounds || palettes != prompt_bench::palette_calls ||
                                !prompt_bench::same_ram(m.ram, expected, std::min(initial.r[15], c.r[15])) ||
                                c.pc != wanted.pc || std::memcmp(c.r, wanted.r, sizeof c.r) ||
                                gsp_get_st(&c) != gsp_get_st(&wanted)) {
                                printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final "
                                       "st=%x/%x\n",
                                       addr, choice, kind, input, m.ram == expected, actual.size(), want.size(),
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
