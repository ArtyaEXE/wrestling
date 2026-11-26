#include "effect_bench.h"

int check_impacts()
{
    using namespace particle_bench;
    namespace M = eq::mproc;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), proc = owner + 2 * M::SPRCSIZ;
    for (bool follow : {false, true}) for (unsigned style = 0; style < 8; ++style) {
        const auto start = a.symbol(follow ? "impact_proc" : "impact_proc2");
        const auto wake = a.symbol(follow ? "SPECIAL::__blk318.loop.wake" : "SPECIAL::__blk318.loop0.wake");
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state") || !hooks(*m, m == &b)) return 2;
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A13] = proc;
            c.r[A12] = proc + M::SPRCSIZ - 64;
            c.r[A10] = owner;
            const auto table = m->symbol(style < 4 ? "__blk318#salt_exp_tbl" : "__blk318#exp_tbl");
            wr_long(&c, proc + M::PDATA, rd_long(&c, table + 32 * (style % 4)));
            wr_long(&c, proc + M::PDATA + 32, 0x1541234);
            wr_long(&c, proc + M::PDATA + 64, 0xff9800fd);
            wr_word(&c, proc + M::PDATA + 96, 0x400);
            wr_long(&c, proc + M::PDATA + 112, 0x8002);
            wr_long(&c, proc + M::PDATA + 144, 0xfffd0003);
            wr_word(&c, proc + M::PDATA + 176, eq::sys::DMAWNZ | (style & 1 ? eq::display::M_FLIPH : 0));
            wr_long(&c, proc + M::PDATA + 224, m->symbol("SALTTR_P"));
        }
        for (auto *m : {&a, &b}) {
            if (!hooks(*m, m == &b)) return 2;
            auto &c = m->cpu;
            // Untranslated callers of special_ani return via A12 rather than the CPU stack.
            c.r[A12] -= 32;
            wr_long(&c, c.r[A12], kGspBack);
            c.r[A11] = style + 2;
            const auto special = m->symbol("special_ani");
            if (!gsp_run_until(&c, special, kGspBack)) return 2;
            if (m == &b && (!gsp_native_find(special) || !gsp_native_find(special)->calls)) return 2;
        }
        if (!same(a, b)) return 1;
        auto entry = start;
        for (unsigned frame = 0; ; ++frame) {
            uint32_t next[2]{};
            for (auto *m : {&a, &b}) {
                if (!hooks(*m, m == &b)) return 2;
                auto &c = m->cpu;
                wr_long(&c, owner + eq::plyr::OBJ_XVEL, 0xffff5001u * (frame + 1));
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "impact follow %d style %u frame %u status %08x/%08x\n",
                             follow, style, frame, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (!next[0]) break;
            if (frame > 100 || next[0] != wake) return 2;
            entry = wake;
        }
    }
    return 0;
}
