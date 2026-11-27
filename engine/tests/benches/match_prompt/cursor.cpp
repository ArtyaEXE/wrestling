#include "machine/machine.h"
#include "palette_calls.h"
#include "../sound_writes.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_match_prompt(const native::SymbolLookup &, std::string &);
}
int check_cursor()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto hi = sym("set_pcurs_pos"), flash = sym("flash_pcurs");
    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                            [&](auto &x) { return x.start <= hi && hi < x.end; });
    if (mod == gsp_modules + gsp_nmodules) return 2;
    const auto sl = sym("PRCSLP"), snd = sym("triple_sound"), suicide = sym("SUCIDE");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0, board_writes = 0;
    sound_bench::Output sound;
    sound.attach(m);
    for (auto addr : {hi, flash})
        for (unsigned choice : {0u, 1u, 2u, 3u, 0xfffffffdu})
            for (unsigned picked : {0u, 1u})
                for (unsigned player : {0u, 2u})
                    for (unsigned shared : {0u, 1u})
                        for (unsigned pair : {0u, 1u, 2u, 3u})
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
                                c.r[10] = picked;
                                c.r[11] = player;
                                for (unsigned i = 0; i < 4; i++) {
                                    const uint32_t sprite = 0x01230000 + (shared ? i % 2 : i) * 0x800;
                                    gsp_wr(&c, sym("pcurs_obj") + 32 * i, 32, sprite);
                                    gsp_wr(&c, sprite + 0xf0, 16, (i % 2) ? 0x8000 : 0x4192);
                                    gsp_wr(&c, sprite + 0xb0, 16, (pair & (1u << (i / 2))) ? 440 : 349);
                                }
                                sound_bench::prepare(m);
                                c.pc = addr;
                                c.budget = 500000;
                                auto initial = c;
                                auto ram = m.ram;
                                auto run = [&](std::vector<State> &events) {
                                    for (unsigned i = 0;
                                         i < 15000 && c.pc != kGspBack && c.pc != suicide && !c.stop; i++) {
                                        if (c.pc >= mod->start && c.pc < mod->end) {
                                            mod->fn(&c);
                                            continue;
                                        }
                                        if (c.pc == snd) {
                                            const auto back = gsp_rd(&c, c.r[15], 32);
                                            if (!gsp_run_until(&c, snd, back)) return false;
                                            continue;
                                        }
                                        State e{};
                                        e[0] = c.pc;
                                        e[1] = gsp_get_st(&c);
                                        e[2] = gsp_rd(&c, c.r[15], 32);
                                        std::copy_n(c.r, 32, e.begin() + 3);
                                        events.push_back(e);
                                        if (c.pc == sl) {
                                            const auto field = c.r[9] + 0xf0;
                                            gsp_wr(&c, field, 16, gsp_rd(&c, field, 16) ^ 0x400u);
                                        } else {
                                            printf("unexpected target %08x\n", c.pc);
                                            return false;
                                        }
                                        c.pc = gsp_pop(&c);
                                    }
                                    return c.pc == (addr == hi ? kGspBack : suicide) && !c.stop;
                                };
                                std::vector<State> actual, want;
                                gsp_native_clear();
                                sound.writes.clear();
                                if (!run(want)) return 2;
                                const auto sounds = sound.writes;
                                board_writes += unsigned(sounds.size());
                                sound.writes.clear();
                                auto expected = m.ram;
                                auto wanted = c;
                                std::copy(ram.begin(), ram.end(), m.ram.begin());
                                c = initial;
                                if (!game::register_match_prompt(sym, error)) return 2;
                                sound_bench::prepare(m);
                                if (!run(actual)) return 2;
                                if (!gsp_native_find(addr)->calls || actual != want || sounds != sound.writes || !prompt_bench::same_ram(m.ram, expected, std::min(initial.r[15], c.r[15]), sounds) ||
                                    std::memcmp(c.r, wanted.r, sizeof c.r) ||
                                    gsp_get_st(&c) != gsp_get_st(&wanted)) {
                                    printf("mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu "
                                           "final st=%x/%x\n",
                                           addr, choice, shared, pair, m.ram == expected, actual.size(),
                                           want.size(), gsp_get_st(&c), gsp_get_st(&wanted));
                                    for (unsigned j = 0; j < 32; ++j) if (c.r[j] != wanted.r[j])
                                        std::fprintf(stderr, "cursor register %u %08x/%08x\n", j, c.r[j], wanted.r[j]);
                                    if (sound.writes != sounds) std::fprintf(stderr, "cursor board writes differ: %zu/%zu\n",
                                                                             sound.writes.size(), sounds.size());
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
    return board_writes ? 0 : 2;
}
