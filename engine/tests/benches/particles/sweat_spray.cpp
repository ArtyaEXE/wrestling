#include "effect_bench.h"

int check_sweat_spray()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    namespace D = eq::display;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), proc = owner + eq::mproc::SPRCSIZ * 2;
    const auto wake = a.symbol("SPECIAL::__blk1166.lp2.wake");
    const unsigned wrestlers[] = {0, 1, 2, 3, 4, 5, 6, 8};
    for (unsigned type = 0; type < 7; ++type) for (unsigned variant = 0; variant < 16; ++variant) {
        const auto initial = a.symbol(type == 6 ? "DO_BLOOD_1" : ((variant & 2) ? "AUTOMATIC_SWEAT" : "CREATE_SWEAT"));
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state") || !hooks(*m, false)) return 2;
            auto sym = [&](const char *name) { return m->symbol(name); };
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A11] = owner;
            c.r[A13] = proc;
            c.r[A8] = c.r[SP] - 0x2000;
            c.r[A9] = variant & 2 ? D::M_FLIPH : 0;
            wr_word(&c, c.r[A8], type * 64);
            wr_word(&c, c.r[A8] + 16, type == 5 && variant == 0 ? 0 : 1001);
            wr_word(&c, owner + W::WRESTLERNUM, wrestlers[variant / 2]);
            wr_word(&c, owner + W::OBJ_CONTROL, 0x0400 | ((variant & 1) ? D::M_FLIPH : 0));
            wr_long(&c, owner + W::OBJ_XPOS, 0x1235678);
            wr_long(&c, owner + W::OBJ_YPOS, 0xffcdeb13);
            wr_long(&c, owner + W::OBJ_ZPOS, 0x41280fa);
            wr_long(&c, sym("RAND"), 0x32d7f55du * (1 + type + variant));
            wr_word(&c, sym("ROLLING_COUNT"), variant & 1);
            wr_word(&c, sym("NUM_OPPS"), type == 5 && variant >= 12 ? 3 : (variant & 2 ? 4 : 1));
            wr_word(&c, sym("no_debris"), type == 5 && variant == 3);
            wr_word(&c, sym("reduce_bog"), type == 5 && variant == 4);
        }
        auto entry = initial;
        for (unsigned tick = 0; ; ++tick) {
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *name){ return m->symbol(name); };
                if (!hooks(*m, m == &b) || (m == &b && !register_particle_sweat(sym, error))) return 2;
                auto &c = m->cpu;
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "spray type %u variant %u tick %u status %08x/%08x\n", type, variant, tick,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (!next[0]) break;
            if (next[0] != wake || tick >= 100) return 2;
            entry = wake;
        }
    }
    return 0;
}
