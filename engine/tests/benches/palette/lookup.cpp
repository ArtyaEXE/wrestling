#include "../machine_compare.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::sys;
namespace L = eq::progress_asm;
}

int check_lookup()
{
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned count = 0;
    for (const char *entry : {"pal_find", "pal_clean", "IGNORE_THIS_PAL"})
        for (unsigned requested : {0u, 1u, 2u, 3u, 19u, 79u, 81u, ~0u})
            for (unsigned mode = 0; mode < 8; ++mode) {
                for (auto *m : {&a, &b}) {
                    auto &c = m->cpu;
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    std::fill(m->ram.begin(), m->ram.end(), 0);
                    gsp_set_st(&c, 0xf0000030);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0xfce20010u + 49 * i;
                    c.r[SP] = P::STCKST;
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    const auto maps = sym("PALRAM"), blocks = sym("PAL_BLOC_START"), pool = sym("OBJSTR");
                    auto palette = [](unsigned i) { return i == 3 ? 0 : i == 19 ? 0x80001234u : 0x12a000u + i * 32; };
                    for (unsigned i = 0; i < P::NUMPAL; ++i)
                        wr_long(&c, maps + P::PALRSIZ * i, palette(i));
                    wr_long(&c, blocks + L::P_WHICH_PAL, palette(19));
                    wr_long(&c, blocks + (L::NUM_PAL_BLOC - 1) * L::P_SIZE + L::P_WHICH_PAL, palette(79));
                    wr_word(&c, sym("IGNORE_SPECIAL"), mode & 4);
                    auto list = [&](unsigned first, const char *head, unsigned stride) {
                        auto link = sym(head);
                        for (unsigned i = first; i < P::NUMPAL; i += stride) {
                            const auto object = pool + i * eq::display::OBSIZ;
                            wr_long(&c, link, object);
                            wr_word(&c, object + eq::display::OPAL, i * 0x101);
                            link = object;
                        }
                    };
                    if (mode & 1) list(1, "OBJLST", 4);
                    if (mode & 2) list(2, "BAKLST", 4);
                    c.r[A0] = requested == ~0u ? requested : palette(requested);
                    if (m == &b && !register_palette_lists(sym, error)) return 2;
                    const auto addr = sym(entry);
                    if (!gsp_call(&c, addr)) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(addr)->calls) return 2;
                }
                if (!machine_comparison::same(a, b)) {
                    std::fprintf(stderr, "%s request %u mode %u status %08x/%08x\n", entry, requested, mode,
                                 gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                ++count;
            }
    std::printf("%u palette lookups, ladder reservations and cleanups matched\n", count);
    return 0;
}
