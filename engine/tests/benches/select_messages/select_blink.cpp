#include "../palette_fixture.h"
#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_select_messages(const native::SymbolLookup &, std::string &);
}
int check_select_blink()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto start = sym("blink_rndper"), lookup = sym("pal_getf"), sleep = sym("PRCSLP"),
               red = sym("FNT9RED_P");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr :
         {start, sym("SELECT::__blk260.x.wake"), sym("SELECT::__blk260.x2.wake")})
        for (unsigned n : {0u, 1u, 3u, 9u})
            for (unsigned mode : {0u, 1u, 2u, 3u})
                for (unsigned flags : {0x30u, 0xf0000030u}) {
                    auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                            [&](auto &x) { return x.start <= addr && addr < x.end; });
                    if (mod == gsp_modules + gsp_nmodules) return 2;
                    c = blank;
                    std::fill(m.ram.begin(), m.ram.end(), 0x55);
                    palette_fixture::reset(m);
                    for (int r = 0; r < 32; r++)
                        c.r[r] = 0x98765u + r * 17u;
                    c.r[15] = 0x01278000;
                    gsp_set_st(&c, flags);
                    gsp_push(&c, kGspBack);
                    const unsigned base = 0x01240000;
                    gsp_wr(&c, sym("OBJLST"), 32, n ? base : 0);
                    // Real color maps: slot zero, two distinct slots, or both requests denied by a full queue.
                    const auto maps = sym("PALRAM"), transfers = sym("PALTRAM");
                    const uint32_t rslot = mode & 1 ? 0 : 1, wslot = mode & 2 ? 3 : 2;
                    const auto rpal = mode == 3 ? 0 : rslot * 0x101;
                    const auto wpal = mode == 3 ? 0 : wslot * 0x101;
                    if (mode == 3) {
                        for (unsigned i = 0; i < eq::sys::NUMPALT; ++i)
                            gsp_wr(&c, transfers + i * eq::sys::PALTSIZ, 16, 1);
                    } else {
                        gsp_wr(&c, maps + rslot * eq::sys::PALRSIZ, 32, red);
                        gsp_wr(&c, maps + wslot * eq::sys::PALRSIZ, 32, sym("FNT9WHT_P"));
                    }
                    for (unsigned i = 0; i < 10; i++) {
                        const auto entry = base + i * 0x300;
                        gsp_wr(&c, entry, 32, i + 1 < n ? entry + 0x300 : 0);
                        gsp_wr(&c, entry + 0x190, 16, 0x701 + (i + mode) % 4);
                        gsp_wr(&c, entry + 0x150, 16, (i % 3 == 0) ? rpal : (i % 3 == 1) ? wpal : 0x700);
                    }
                    c.r[14] = base;
                    c.r[2] = 0x702 + mode % 2;
                    c.r[0] = wpal;
                    c.r[9] = rpal;
                    c.pc = addr;
                    auto initial = c;
                    auto ram = m.ram;
                    auto run = [&](std::vector<State> &events) {
                        unsigned ticks = 0;
                        for (unsigned i = 0; i < 150 && !c.stop; i++) {
                            if (c.pc >= mod->start && c.pc < mod->end) {
                                c.budget = 4000;
                                mod->fn(&c);
                                continue;
                            }
                            if (c.pc == lookup) {
                                if (!palette_fixture::finish_original_call(&c)) return false;
                                continue;
                            }
                            State e{};
                            e[0] = c.pc;
                            e[1] = gsp_get_st(&c);
                            e[2] = gsp_rd(&c, c.r[15], 32);
                            std::copy_n(c.r, 32, e.begin() + 3);
                            events.push_back(e);
                            if (c.pc == sleep) {
                                if (++ticks == 3) return true;
                            } else
                                return false;
                            c.pc = gsp_pop(&c);
                        }
                        return false;
                    };
                    std::vector<State> actual, want;
                    gsp_native_clear();
                    if (!run(want)) return 2;
                    auto expected = m.ram;
                    auto wanted = c;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    if (!game::register_select_messages(sym, error) || !run(actual)) {
                        printf("run: %s pc=%x\n", error.c_str(), c.pc);
                        return 2;
                    }
                    if (!gsp_native_find(addr)->calls || actual != want || !palette_fixture::same_live_ram(m.ram, expected, initial.r[15]) ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf("mismatch addr=%x list=%u mode=%u flags=%x RAM=%d events=%zu/%zu final st=%x/%x\n",
                               addr, n, mode, flags, m.ram == expected, actual.size(), want.size(), gsp_get_st(&c),
                               gsp_get_st(&wanted));
                        for (size_t j = 0; j < std::min(actual.size(), want.size()); j++)
                            if (actual[j] != want[j]) {
                                for (int k = 0; k < 35; k++)
                                    if (actual[j][k] != want[j][k])
                                        printf("event %zu field %d %x/%x\n", j, k, actual[j][k], want[j][k]);
                                break;
                            }
                        return 1;
                    }
                    count++;
                }
    printf("%u select palette flows match calls, RAM, flags and registers over three phases\n", count);
    return 0;
}
