#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
}

int check_allocation()
{
    std::array<machine::Machine, 3> machines;
    std::string error;
    for (auto &machine : machines) if (!machine.init("../../xlat", error)) return 2;
    unsigned runs = 0, direct_runs = 0;
    enum Mode { hit, spare, reclaim, protected_reclaim, exhausted, null_source, reset };
    for (auto mode : {hit, spare, reclaim, protected_reclaim, exhausted, null_source, reset})
        for (unsigned first : {0u, 1u, 35u, 79u}) for (unsigned busy : {0u, 3u, eq::sys::NUMPALT}) {
            for (unsigned side = 0; side < (mode == reset ? 2u : 3u); ++side) {
                auto &m = machines[side];
                auto &c = m.cpu;
                gsp_native_clear();
                gsp_ram = m.ram.data();
                gsp_set_st(&c, 0xf0000030);
                std::fill(m.ram.begin(), m.ram.end(), 0);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xdb0100u + 37 * i;
                c.r[SP] = eq::sys::STCKST;
                if (busy == eq::sys::NUMPALT) c.r[A2] |= 0x80000000u;
                auto sym = [&](const char *n) { return m.symbol(n); };
                const auto pool = sym("OBJSTR"), maps = sym("PALRAM"), colors = sym("FADERAM");
                const auto wanted = mode == null_source ? 0u : colors;
                wr_word(&c, colors, first + 2);
                for (unsigned i = 0; i < eq::sys::NUMPAL; ++i) {
                    uint32_t ptr = 0xf0123000u + i * 128;
                    if (i == first && (mode == spare || mode == null_source)) ptr = 0;
                    if (i == first && mode == hit) ptr = wanted;
                    wr_long(&c, maps + i * eq::sys::PALRSIZ, ptr);
                }
                if (mode == reclaim || mode == protected_reclaim || mode == exhausted) {
                    const auto unused = first ? first : 1;
                    if (mode == protected_reclaim) {
                        wr_word(&c, sym("IGNORE_SPECIAL"), 1);
                        wr_long(&c, sym("PAL_BLOC_START") + eq::progress_asm::P_WHICH_PAL,
                                rd_long(&c, maps + unused * eq::sys::PALRSIZ));
                    }
                    auto link = sym("BAKLST");
                    for (unsigned i = 1; i < eq::sys::NUMPAL; ++i) {
                        if (mode != exhausted && i == unused) continue;
                        const auto object = pool + i * eq::display::OBSIZ;
                        wr_long(&c, link, object);
                        wr_word(&c, object + eq::display::OPAL, i * 0x101);
                        link = object;
                    }
                }
                for (unsigned i = 0; i < eq::sys::NUMPALT; ++i) {
                    const auto slot = sym("PALTRAM") + i * eq::sys::PALTSIZ;
                    wr_word(&c, slot, i < busy ? i + 1 : 0);
                    wr_long(&c, slot + eq::sys::PALSRC, 0x84012340u);
                    wr_word(&c, slot + eq::sys::PALDEST, 7);
                }
                c.r[A0] = wanted;
                const auto entry = sym(mode == reset ? "pal_init" : "pal_getf");
                if (side != 0 && !register_palette_allocation(sym,error)) return 2;
                if (side == 2) {
                    std::array<uint32_t, 32> registers;
                    std::copy_n(c.r, registers.size(), registers.begin());
                    const auto flags = gsp_get_st(&c);
                    const auto palette_code = allocate_foreground_palette(&c, wanted);
                    if (!std::equal(registers.begin(), registers.end(), c.r) || gsp_get_st(&c) != flags ||
                        palette_code != machines[0].cpu.r[A0] ||
                        !machine_comparison::same(machines[0], m, 256, UINT32_MAX, 0)) {
                        std::fprintf(stderr, "direct palette mode %u slot %u queue %u\n", mode, first, busy);
                        return 1;
                    }
                    ++direct_runs;
                } else {
                    if (!gsp_call(&c,entry)) return side == 0 ? 2 : 1;
                    if (side == 1 && !gsp_native_find(entry)->calls) return 2;
                }
            }
            const auto &a = machines[0], &b = machines[1];
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"palette allocation mode %u slot %u queue %u status %08x/%08x\n",
                             mode,first,busy,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++runs;
        }
    std::printf("%u complete palette allocations and resets matched; %u calls also matched the direct entry\n",
                runs, direct_runs);
    return 0;
}
