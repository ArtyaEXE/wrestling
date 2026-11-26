#include "../match_prompt/palette_calls.h"
#include "xlat/eq.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game
{
bool register_match_choice(const SymbolLookup &, std::string &);
bool register_match_prompt(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
} // namespace wwf::game

namespace
{
using namespace wwf;
using namespace game;
using Child = std::array<uint32_t, 7>;
std::vector<Child> children;

int create_child(gsp_t *c)
{
    children.push_back({c->r[A1], c->r[A7], c->r[A8], c->r[A9], c->r[A10], c->r[A11], c->r[SP]});
    c->r[A0] = 0x01237000;
    return returns(c);
}
struct Tick {
    uint32_t next, ticks;
    std::array<uint32_t, 6> process;
    std::array<uint32_t, 2> confirmed;
    bool operator==(const Tick &b) const
    {
        return next == b.next && ticks == b.ticks && process == b.process && confirmed == b.confirmed;
    }
};
} // namespace

int check_two_choice()
{
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error))
        return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    unsigned cases = 0;
    for (unsigned buttons : {0u, 1u, 2u, 3u})
        for (unsigned lower : {0u, 1u, 2u, 3u})
            for (unsigned change : {0u, 1u, 2u, 3u})
                for (bool short_timer : {false, true}) {
                    std::vector<Tick> original;
                    std::vector<Child> wanted_children;
                    decltype(prompt_bench::palette_calls) wanted_palettes, wanted_sounds;
                    std::vector<uint8_t> expected_ram;
                    for (bool cpp : {false, true}) {
                        gsp_native_clear();
                        if (cpp && (!register_wrestle_leaves(sym, error) || !register_match_prompt(sym, error) ||
                                    !register_match_choice(sym, error)))
                            return 2;
                        if (!gsp_native_register(sym("GETPRC"), 1, create_child, "test cursor flash child") ||
                            !gsp_native_register(sym("pal_getf"), 1, prompt_bench::palette, "test palette") ||
                            !gsp_native_register(sym("triple_sound"), 1, prompt_bench::sound<true>, "test sound"))
                            return 2;
                        c = blank;
                        std::fill(m.ram.begin(), m.ram.end(), 0);
                        c.r[SP] = 0x01278000;
                        c.r[A12] = 0x01270000;
                        c.r[A8] = 0x41167434;
                        c.r[A10] = 0x65959242;
                        gsp_set_st(&c, 0x30);
                        wr_long(&c, c.r[A12], kGspBack);
                        for (unsigned i = 0; i < 12; ++i)
                            wr_long(&c, sym("sel_objects") + 32 * i, 0x01230000 + i * 0x400);
                        for (unsigned i = 0; i < 4; ++i)
                            wr_long(&c, sym("pcurs_obj") + 32 * i, 0x01240000 + i * 0x400);
                        children.clear();
                        prompt_bench::palette_calls.clear();
                        prompt_bench::sounds.clear();
                        std::vector<Tick> ticks;
                        auto next = sym("ind_select");
                        for (unsigned frame = 0; next != kGspBack && frame < 680; ++frame) {
                            if (short_timer && frame == 1)
                                c.r[A11] = 3;
                            const auto sw = sym("switches_cur");
                            wr_long(&c, sw, 0);
                            wr_long(&c, sw + 32, 0);
                            for (unsigned player = 0; player < 2; ++player) {
                                const auto mask = 1u << player;
                                const auto joy = rd_word(&c, sym("joy_offs") + 16 * player),
                                           but = rd_word(&c, sym("but_offs") + 16 * player);
                                unsigned direction = frame <= 2 && (lower & mask) ? 2 : 0;
                                if (change == 1 && frame == 3)
                                    direction = 1;
                                if (change == 2 && frame == 3)
                                    direction = 3;
                                if (change == 3 && player == 1 && frame <= 75)
                                    direction = 4;
                                gsp_wr(&c, sw + joy, 4, direction);
                                if ((buttons & mask) && frame >= 4 + player)
                                    gsp_wr(&c, sw + but, 3, 1);
                            }
                            c.pc = next;
                            c.budget = 100000;
                            const auto sleep = sym("PRCSLP");
                            while (c.pc != sleep && c.pc != kGspBack && !c.stop && c.budget > 0) {
                                const auto *mod =
                                    std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                                 [&](const auto &x) { return x.start <= c.pc && c.pc < x.end; });
                                if (mod == gsp_modules + gsp_nmodules)
                                    return 2;
                                mod->fn(&c);
                            }
                            if (c.stop || (c.pc != sleep && c.pc != kGspBack))
                                return 2;
                            next = c.pc == sleep ? gsp_pop(&c) : kGspBack;
                            ticks.push_back({next,
                                             next == kGspBack ? 0 : c.r[A0],
                                             {c.r[A8], c.r[A9], c.r[A10], c.r[A11], c.r[A12], c.r[SP]},
                                             {rd_word(&c, sym("p1sel")), rd_word(&c, sym("p2sel"))}});
                        }
                        if (next != kGspBack || c.r[A12] != 0x01270020 || c.r[A8] != 0x41167434 ||
                            c.r[A10] != 0x65959242)
                            return 1;
                        if (!cpp) {
                            original = std::move(ticks);
                            wanted_children = children;
                            expected_ram = m.ram;
                            wanted_palettes = prompt_bench::palette_calls;
                            wanted_sounds = prompt_bench::sounds;
                        } else if (ticks != original || children != wanted_children ||
                                   wanted_palettes != prompt_bench::palette_calls ||
                                   wanted_sounds != prompt_bench::sounds ||
                                   !prompt_bench::same_ram(m.ram, expected_ram, c.r[SP])) {
                            std::fprintf(
                                stderr,
                                "two-choice buttons=%u lower=%u change=%u short=%d ticks=%zu/%zu children=%zu/%zu\n",
                                buttons, lower, change, short_timer, ticks.size(), original.size(), children.size(),
                                wanted_children.size());
                            return 1;
                        }
                    }
                    ++cases;
                }
    std::printf("%u independent match choices agree through all confirmations, cursor flashes and timeout\n", cases);
    return 0;
}
