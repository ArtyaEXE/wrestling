#include "machine/machine.h"
#include "game/game.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game
{
bool register_dcs_logo(const native::SymbolLookup &, std::string &);
}
using Blit = std::array<uint16_t, 12>;
static std::vector<Blit> blits;
int check_logo_spin()
{
    using namespace wwf;
    machine::Machine m;
    std::string error;
    if (!m.init("../../xlat", error)) return 2;
    auto sym = [&](const char *s) { return m.symbol(s); };
    auto &c = m.cpu;
    const auto blank = c;
    const auto spin = sym("ADD_PIXEL_ROT"), setup = sym("SET_UP_PAL"), group = 0xff8db720u, row = 0xff8db800u;
    m.dma_draw = [](void *, const uint16_t *regs) {
        Blit call{};
        std::copy_n(regs, 12, call.begin());
        blits.push_back(call);
    };
    const auto table = sym("DCS_BIT_TABLE");
    using State = std::array<uint32_t, 35>;
    unsigned count = 0;
    for (auto addr : {spin, setup, group, row})
        for (unsigned color : {0u, 0x31u, 0xffa5u})
            for (unsigned mode : {0u, 1u, 2u, 3u})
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
                    std::fill(m.fb.begin(), m.fb.end(), 0x6677);
                    std::fill_n(m.dma, 16, 0);
                    m.dma[8] = 0x25;
                    gsp_wr(&c, sym("DCS_PAL"), 16, color);
                    gsp_wr(&c, sym("page_addr"), 16, mode);
                    gsp_wr(&c, sym("page_addr") + 16, 16, mode * 128);
                    for (unsigned i = 0; i < 1364; i++) {
                        const uint32_t entry = table + i * 160;
                        gsp_wr(&c, entry, 32, 0x01020304u + i);
                        gsp_wr(&c, entry + 32, 32, 0xa0b0c0d0u - i);
                        gsp_wr(&c, entry + 64, 32, (i & 1) ? 0x10300u : 0xffffc000u);
                        gsp_wr(&c, entry + 96, 32, mode * (i & 7) * 0x1400);
                        gsp_wr(&c, entry + 128, 32, ((i * 11) % 380) << 16);
                    }
                    c.r[17] = (mode == 3 && addr == setup) ? 0x01231000 : 0x01a00010;
                    gsp_wr(&c, 0x01231000, 32, 0x80000000);
                    c.r[3] = color;
                    c.r[4] = 0x2000;
                    c.r[5] = 64;
                    c.r[9] = mode + 1;
                    c.r[10] = 0x4c000;
                    c.r[11] = 0xffff8;
                    c.r[12] = table;
                    c.r[13] = mode + 1;
                    c.pc = addr;
                    c.budget = 500000;
                    auto initial = c;
                    auto ram = m.ram;
                    auto fb = m.fb;
                    Blit unused{};
                    uint16_t dma[16];
                    std::copy_n(m.dma, 16, dma);
                    auto run = [&](std::vector<State> &events) {
                        blits.clear();
                        if (addr == setup && mode == 3) {
                            c.budget = 1;
                            mod->fn(&c);
                            if (c.pc != addr) return false;
                            gsp_wr(&c, 0x01231000, 32, 0);
                        }
                        c.budget = 1000000;
                        for (unsigned i = 0; i < 6000 && c.pc != kGspBack && !c.stop; i++) {
                            if (c.pc < mod->start || c.pc >= mod->end) return false;
                            mod->fn(&c);
                        }
                        return c.pc == kGspBack && !c.stop;
                    };
                    std::vector<State> actual, want;
                    gsp_native_clear();
                    if (!run(want)) return 2;
                    auto expected = m.ram;
                    auto pixels = m.fb;
                    auto draws = blits;
                    uint16_t wantedDma[16];
                    std::copy_n(m.dma, 16, wantedDma);
                    std::copy_n(dma, 16, m.dma);
                    std::copy(fb.begin(), fb.end(), m.fb.begin());
                    auto wanted = c;
                    std::copy(ram.begin(), ram.end(), m.ram.begin());
                    c = initial;
                    if (!game::register_dcs_logo(sym, error)) return 2;
                    if (!run(actual)) return 2;
                    if (!gsp_native_find(addr)->calls || blits != draws || m.fb != pixels ||
                        !std::equal(m.dma, m.dma + 16, wantedDma) || m.ram != expected ||
                        std::memcmp(c.r, wanted.r, sizeof c.r) || gsp_get_st(&c) != gsp_get_st(&wanted)) {
                        printf(
                            "mismatch addr=%x status=%u button=%u ticks=%u RAM=%d events=%zu/%zu final st=%x/%x\n",
                            addr, color, mode, flags, m.ram == expected, actual.size(), want.size(),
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
