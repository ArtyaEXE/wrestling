#include "effect_bench.h"

int check_eyes()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    namespace P = eq::special;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), request = a.symbol("DO_EYES");
    const auto start = a.symbol("CREATE_EYES"), wake = a.symbol("SPECIAL::__blk1192.lp4.wake");
    for (unsigned seed = 0; seed < 8; ++seed) {
        uint32_t child = 0;
        for (auto *m : {&a, &b}) {
            auto sym = [&](const char *name){ return m->symbol(name); };
            if (!m->load_state("ladder.state") || !hooks(*m, m == &b)) return 2;
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A13] = owner;
            wr_long(&c, sym("RAND"), 0x8bf351d9u * (1 + seed));
            wr_word(&c, owner + W::OBJ_CONTROL, seed & 1 ? eq::display::M_FLIPH : 0);
            wr_long(&c, owner + W::OBJ_XPOS, 0x1237654);
            wr_long(&c, owner + W::OBJ_YPOS, 0xffcd5423);
            wr_long(&c, owner + W::OBJ_ZPOS, 0x41289ab);
            wr_word(&c, owner + W::GROUND_Y, seed & 2 ? 40 : 0xfff0);
            if (!call(&c, request)) return 2;
            if (m == &a) child = c.r[A0];
            if (m == &b && ((!gsp_native_find(request) || !gsp_native_find(request)->calls) || child != c.r[A0])) return 1;
        }
        if (!same(a, b)) return 1;
        for (auto *m : {&a, &b}) m->cpu.r[A13] = child;
        for (unsigned frame = 0; frame <= 120; ++frame) {
            const auto entry = frame ? wake : start;
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                if (!hooks(*m, m == &b)) return 2;
                auto &c = m->cpu;
                if (frame == 1 && (seed & 4)) {
                    // Touch the ground exactly, with a velocity that loses a fraction on the bounce.
                    wr_long(&c, child + P::SP_OBJ_YVEL, 0xffff8001);
                    wr_long(&c, child + P::SP_OBJ_YPOS, rd_long(&c, child + P::SP_GROUND_Y) + 0xffff);
                }
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "eyes seed %u frame %u status %08x/%08x\n", seed, frame,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (next[0] != (frame == 120 ? 0 : wake)) return 2;
        }
    }
    return 0;
}
