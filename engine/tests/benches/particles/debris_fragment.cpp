#include "effect_bench.h"

int check_debris_fragment()
{
    using namespace particle_bench;
    namespace P = eq::special;
    namespace W = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), proc = owner + eq::mproc::SPRCSIZ * 2;
    const auto start = a.symbol("react_debris2"), wake = a.symbol("SPECIAL::__blk1116.lp.wake");
    for (unsigned row = 0; row < 9; ++row) for (unsigned mode = 0; mode < 4; ++mode) {
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state") || !hooks(*m, false)) return 2;
            auto sym = [&](const char *name){ return m->symbol(name); };
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A13] = proc;
            c.r[A11] = owner;
            c.r[A8] = c.r[SP] - 0x2000;
            wr_word(&c, c.r[A8], -9);
            wr_word(&c, c.r[A8] + 16, 19);
            wr_word(&c, c.r[A8] + 32, 13);
            const auto presets = sym("__blk1089#debris_table");
            c.r[A10] = rd_long(&c, presets + 32 * (row % 8));
            if (row == 8) {
                // Independent descriptor with nonzero random Z position and deterministic velocities/life.
                const auto custom = c.r[A8] + 256;
                for (unsigned off = 0; off < 352; off += 16)
                    wr_word(&c, custom + off, rd_word(&c, c.r[A10] + off));
                c.r[A10] = custom;
                wr_word(&c, custom + 80, 21);
                for (unsigned off : {192u, 224u, 256u}) wr_long(&c, custom + off, 0);
                wr_word(&c, custom + 336, 0);
            }
            wr_word(&c, owner + W::PLYR_SIDE, row & 1);
            wr_word(&c, owner + W::INRING, row & 2);
            wr_word(&c, owner + W::GROUND_Y, row & 4 ? 27 : 0xffdf);
            wr_word(&c, owner + W::OBJ_CONTROL, row & 1 ? eq::display::M_FLIPH : 0);
            wr_word(&c, owner + W::OBJ_XPOSINT, 300);
            wr_word(&c, owner + W::OBJ_YPOSINT, 24);
            wr_word(&c, owner + W::OBJ_ZPOSINT, 0x3a2);
            wr_long(&c, sym("RAND"), 0xa7cde761u * (row + 1));
            wr_word(&c, sym("debris_count"), mode == 2 ? 30 : 0);
            wr_long(&c, proc + P::SP_ANIMPTR, mode == 1 ? sym("bat_anim") : sym("skull_anim"));
            if (mode == 2) {
                // At capacity the original jumps straight to the common sprite cleanup.
                if (!call(&c, sym("sp_create_obj")) || !call(&c, sym("sp_create_shadow"))) return 2;
            }
        }
        auto entry = start;
        for (unsigned tick = 0; ; ++tick) {
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *name) { return m->symbol(name); };
                if (!hooks(*m, m == &b) || (m == &b && !register_particle_debris(sym, error))) return 2;
                auto &c = m->cpu;
                if (mode == 3 && tick == 1)
                    wr_long(&c, proc + P::SP_HITGND_CODE, sym("DUMRETS"));
                if (mode == 3 && tick == 3) wr_word(&c, proc + P::SP_DIE, 1);
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "fragment row %u mode %u tick %u status %08x/%08x\n",
                             row, mode, tick, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (!next[0]) break;
            if (tick >= 160 || next[0] != wake) return 2;
            entry = wake;
        }
    }
    return 0;
}
