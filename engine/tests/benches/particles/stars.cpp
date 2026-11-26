#include "effect_bench.h"

int check_stars()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR");
    for (unsigned character : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u}) for (bool flip : {false, true}) {
        uint32_t child = 0;
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state") || !hooks(*m, m == &b)) return 2;
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A13] = owner;
            c.r[A10] = character == 6 ? 2 : 0;
            wr_word(&c, owner + W::OBJ_CONTROL, flip ? eq::display::M_FLIPH : 0);
            wr_word(&c, owner + W::OBJ_XPOSINT, 0x123);
            wr_word(&c, owner + W::OBJ_YPOSINT, 0xfff0);
            wr_word(&c, owner + W::OBJ_ZPOSINT, 0x412);
            wr_word(&c, owner + W::STARS_FLAG, 0);
            wr_word(&c, owner + W::WRESTLERNUM, character);
            if (!call(&c, m->symbol("create_dizzy_proc"))) return 2;
            if (m == &a) child = c.r[A9];
            if (m == &b && (!gsp_native_find(m->symbol("create_dizzy_proc"))->calls || child != c.r[A9])) return 1;
        }
        if (!same(a, b)) return 1;
        for (auto *m : {&a, &b}) {
            if (!hooks(*m, m == &b) || !call(&m->cpu, m->symbol("create_dizzy_proc"))) return 2;
            m->cpu.r[A13] = child;
        }
        if (!same(a, b)) return 1;
        auto entry = a.symbol("dizzy_proc");
        const auto wake = a.symbol("SPECIAL::__blk254.loop.wake");
        for (unsigned frame = 0; frame <= 100; ++frame) {
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                if (!hooks(*m, m == &b)) return 2;
                auto &c = m->cpu;
                wr_word(&c, owner + W::PLYRMODE, frame % 3 ? W::MODE_ONGROUND : 0);
                wr_word(&c, owner + W::NEW_FACING_DIR, frame & 1);
                if (frame == 100) wr_word(&c, owner + W::STARS_FLAG, 0);
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
                if (m == &b && !gsp_native_find(entry)->calls) return 2;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "stars wrestler %u flip %d frame %u status %08x/%08x\n", character, flip,
                             frame, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (next[0] != (frame == 100 ? 0 : wake)) return 2;
            entry = wake;
        }
    }
    return 0;
}
