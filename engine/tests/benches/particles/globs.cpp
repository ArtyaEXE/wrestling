#include "effect_bench.h"

int check_globs()
{
    using namespace particle_bench;
    namespace P = eq::special;
    namespace W = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto parent = a.symbol("SPRCSTR") + 2 * eq::mproc::SPRCSIZ, owner = a.symbol("SPRCSTR");
    const auto wake = a.symbol("SPECIAL::glob_loop.wake");
    const unsigned wrestlers[] = {0, 1, 2, 3, 4, 5, 6, 8};
    for (auto target : {"GLOB_BLOOD", "GLOB_SWEAT", "SPECIAL_GLOB_SWEAT", "SPIN_SWEAT"}) {
        for (unsigned variant = 0; variant < 24; ++variant) {
            const auto entry = a.symbol(target);
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state") || !hooks(*m, false)) return 2;
                auto sym = [&](const char *name){ return m->symbol(name); };
                auto &c = m->cpu;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A13] = parent;
                c.r[A11] = owner;
                c.r[A8] = c.r[SP] - 0x2000;
                wr_word(&c, c.r[A8], entry == sym("GLOB_SWEAT") ? (variant % 6) * 64 : variant % 11);
                wr_word(&c, c.r[A8] + 16, variant % 5);
                wr_word(&c, owner + W::WRESTLERNUM, wrestlers[variant % 8]);
                wr_word(&c, owner + W::OBJ_CONTROL, (variant & 1 ? eq::display::M_FLIPH : 0) | (variant & 2 ? 0x8400 : 0));
                wr_word(&c, owner + W::GROUND_Y, variant & 2 ? 55 : 0xffe0);
                wr_long(&c, owner + W::OBJ_XPOS, variant & 4 ? 0xffdaa321 : 0x1238765);
                wr_long(&c, owner + W::OBJ_YPOS, 0x204321);
                wr_long(&c, owner + W::OBJ_ZPOS, 0x1234567);
                wr_long(&c, sym("RAND"), 0x623cda75u * (1 + variant));
                wr_word(&c, sym("no_debris"), variant == 6);
                wr_word(&c, sym("reduce_bog"), variant == 8);
                wr_word(&c, sym("ROLLING_COUNT"), variant & 1);
            }
            auto pc = entry;
            for (unsigned frame = 0; ; ++frame) {
                uint32_t next[2]{};
                for (auto *m : {&a, &b}) {
                    auto sym = [&](const char *name) { return m->symbol(name); };
                    if (!hooks(*m, m == &b) || (m == &b && !register_particle_sweat(sym, error))) return 2;
                    auto &c = m->cpu;
                    if (frame == 1 && variant >= 16) {
                        wr_long(&c, parent + P::SP_GRAVITY, 0);
                        wr_long(&c, parent + P::SP_OBJ_YVEL, variant & 2 ? 0x10000 : 0);
                        wr_long(&c, parent + P::SP_OBJ_YPOS, rd_long(&c, parent + P::SP_GROUND_Y) - 0x10000);
                    }
                    if (frame == 4 && variant >= 16) wr_word(&c, parent + P::SP_DIE, 1);
                    if (!gsp_run_until(&c, pc, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &b && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
                    next[m == &b] = slept ? gsp_pop(&c) : 0u;
                }
                if (next[0] != next[1] || !same(a, b)) {
                    std::fprintf(stderr, "%s variant %u frame %u status %08x/%08x\n", target, variant, frame,
                                 gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                if (!next[0]) break;
                if (frame >= 150 || next[0] != wake) return 2;
                pc = wake;
            }
        }
    }
    return 0;
}
