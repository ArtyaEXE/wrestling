#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
}

int check_allocation()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned runs = 0;
    enum Mode { hit, spare, reclaim, exhausted, null_source, reset };
    for (auto mode : {hit, spare, reclaim, exhausted, null_source, reset})
        for (unsigned first : {0u, 1u, 35u, 79u}) for (unsigned busy : {0u, 3u, eq::sys::NUMPALT}) {
            for (auto *m : {&a,&b}) {
                auto &c = m->cpu;
                gsp_native_clear();
                gsp_ram = m->ram.data();
                gsp_set_st(&c, 0xf0000030);
                std::fill(m->ram.begin(), m->ram.end(), 0);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xdb0100u + 37 * i;
                c.r[SP] = eq::sys::STCKST;
                if (busy == eq::sys::NUMPALT) c.r[A2] |= 0x80000000u;
                auto sym = [&](const char *n) { return m->symbol(n); };
                const auto pool = sym("OBJSTR"), maps = sym("PALRAM"), colors = sym("FADERAM");
                const auto wanted = mode == null_source ? 0u : colors;
                wr_word(&c, colors, first + 2);
                for (unsigned i = 0; i < eq::sys::NUMPAL; ++i) {
                    uint32_t ptr = 0xf0123000u + i * 128;
                    if (i == first && (mode == spare || mode == null_source)) ptr = 0;
                    if (i == first && mode == hit) ptr = wanted;
                    wr_long(&c, maps + i * eq::sys::PALRSIZ, ptr);
                }
                if (mode == reclaim || mode == exhausted) {
                    auto link = sym("BAKLST");
                    for (unsigned i = 1; i < eq::sys::NUMPAL; ++i) {
                        if (mode == reclaim && i == (first ? first : 1)) continue;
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
                if (m == &b && !register_palette_allocation(sym,error)) return 2;
                if (!gsp_call(&c,entry)) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"palette allocation mode %u slot %u queue %u status %08x/%08x\n",
                             mode,first,busy,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
            ++runs;
        }
    std::printf("%u complete palette allocations and resets matched\n",runs);
    return 0;
}
