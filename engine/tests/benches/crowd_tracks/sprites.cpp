#include "../machine_compare.h"
#include "game/crowd_tracks.h"
#include "xlat/eq.h"

int check_sprites()
{
    using namespace wwf;
    using namespace game;
    namespace D = eq::display;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto wake = a.symbol("CROWD::__blk5.slp.wake"), tracks = a.symbol("CROWDDATA");
    unsigned cases = 0, boundaries = 0;
    for (unsigned mode = 0; mode < 32; ++mode) for (unsigned layer : {0u, 1u, 2u, 57u, 58u, 60u, 0xfffeu}) {
        auto entry = a.symbol("crowd_anim");
        for (unsigned step = 0; step < 4; ++step) {
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *s) { return m->symbol(s); };
                auto &c = m->cpu; game_ram_bytes = m->ram.data(); gsp_native_clear();
                const auto first = sym("OBJSTR"), second = first + D::OBSIZ, image = sym("SPRCSTR");
                if (!step) {
                    gsp_set_st(&c, mode & 1 ? 0xf0000030u : 0x30);
                    for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x14f80100 + i;
                    c.r[SP] = eq::sys::STCKST; c.r[A13] = sym("PRCSTR");
                    m->hcount_seed = 300 + mode; wr_long(&c, sym("RAND"), 0xae207080 + mode);
                    for (uint32_t offset = 0; offset < 31 * 192; offset += 32) wr_long(&c, tracks + offset, 0xc3514721);
                    wr_long(&c, sym("BAKLST"), first); wr_long(&c, first, second); wr_long(&c, second, 0);
                    for (auto obj : {first, second}) {
                        wr_word(&c, obj + D::OZPOS, obj == first ? layer : 58);
                        wr_word(&c, obj + D::OCTRL, 0xa800 | (mode & 2 ? D::M_FLIPH : 0));
                        wr_word(&c, obj + D::OXPOS, 0x7ff0); wr_word(&c, obj + D::OYPOS, 0x8001);
                        wr_word(&c, obj + D::OXVEL, mode & 4 ? 23 : 0xffe5);
                        wr_word(&c, obj + D::OYVEL, mode & 8 ? 19 : 0xfff0);
                        wr_long(&c, obj + D::OSIZE, 0x00150017);
                        wr_long(&c, obj + D::OIMG, mode & 16 ? image : 0);
                    }
                    wr_long(&c, image, 0x00120025); wr_word(&c, image + eq::sys::IANIOFFX, 0xffde);
                    wr_word(&c, image + eq::sys::IANIOFFY, 27); wr_word(&c, image + eq::sys::ICTRL, 0x05a5);
                    wr_long(&c, image + eq::sys::ISAG, 0x12345678);
                } else if (step == 1) {
                    // Substitute the first and last crowd images; exercise the real 30 track updates.
                    for (auto idx : {0, 1, 29}) {
                        wr_word(&c, tracks + idx * 192 + 32, 3);
                        wr_long(&c, tracks + idx * 192 + 48, image);
                    }
                }
                wr_word(&c, sym("PCNT"), step + (mode & 1));
                wr_word(&c, sym("reduce_bog"), mode & (1u << step));
                if (m == &b && !register_crowd_tracks(sym, error)) return 2;
                if (!gsp_run_until(&c, entry, sym("PRCSLP"))) return m == &a ? 2 : 1;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
                if (gsp_pop(&c) != wake) return m == &a ? 2 : 1;
            }
            if (!machine_comparison::same(a, b)) {
                std::fprintf(stderr, "crowd sprites mode %u layer %u step %u flags %08x/%08x\n",
                             mode, layer, step, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu)); return 1;
            }
            entry = wake; ++boundaries;
        }
        ++cases;
    }
    std::printf("%u crowd layouts matched at %u process sleeps\n", cases, boundaries);
    return 0;
}
