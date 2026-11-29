#include "effect_bench.h"

int check_emitters()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    namespace M = eq::mproc;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), target = owner + M::SPRCSIZ;
    const auto proc = owner + 2 * M::SPRCSIZ;
    unsigned cases = 0;
    auto prepare = [&](machine::Machine &m, unsigned seed) {
        if (!m.load_state("ladder.state") || !hooks(m, &m == &b)) return false;
        auto &c = m.cpu;
        c.st_rest &= ~GSP_ST_IE;
        c.r[A13] = proc;
        c.r[A10] = target;
        c.r[A11] = (54u << 16) | 19;
        wr_long(&c, proc + W::WHOIHIT, target);
        wr_long(&c, target + W::WHOHITME, owner);
        wr_word(&c, owner + W::WRESTLERNUM, seed % 9);
        wr_word(&c, target + W::WRESTLERNUM, seed % 9);
        wr_word(&c, owner + W::COMBO_COUNT, seed & 1);
        wr_word(&c, target + W::OBJ_XPOSINT, 0x385);
        wr_word(&c, target + W::OBJ_YPOSINT, 0x31);
        wr_word(&c, target + W::OBJ_ZPOSINT, seed & 2 ? 0xfff0 : 0x429);
        wr_word(&c, target + W::OBJ_CONTROL, seed & 1 ? eq::display::M_FLIPH : 0);
        wr_word(&c, target + W::INRING, seed & 2);
        wr_word(&c, target + W::DEBRIS_Y, 9);
        wr_word(&c, m.symbol("no_debris"), seed == 9);
        wr_word(&c, m.symbol("reduce_bog"), seed == 10);
        wr_word(&c, m.symbol("debris_count"), seed == 8 ? eq::game::DEBRIS_MAX : eq::game::DEBRIS_MAX - 1);
        m.hcount_seed = 0x1234567u + seed;
        wr_long(&c, m.symbol("RAND"), 0x345cfa23u * (1 + seed));
        return true;
    };
    for (const auto *name : {"create_impact", "create_impact2", "create_impact3", "create_impact4",
                             "create_impact5", "create_impact_flykick", "create_impact_salt", "init_special_objlist"}) {
        const auto entry = a.symbol(name);
        for (unsigned seed = 0; seed < 11; ++seed) {
            for (auto *m : {&a, &b}) {
                if (!prepare(*m, seed)) return 2;
                for (auto list : {"plyr1_objlist", "plyr2_objlist", "neutral_objlist"})
                    wr_long(&m->cpu, m->symbol(list), target);
                if (!call(&m->cpu, entry)) return 2;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            }
            if (!same(a,b)) { std::fprintf(stderr, "%s seed %u\n", name, seed); return 1; }
            ++cases;
        }
    }
    for (const auto *name : {"__blk318#explosions", "__blk318#explosions2", "explosions_salt",
                             "__blk318#head_fountain", "__blk318#head_fountain_kick", "und_tombbits", "und_tombbits2"}) {
        for (unsigned seed = 0; seed < 11; ++seed) {
            if (!prepare(a,seed) || !prepare(b,seed)) return 2;
            auto entry = a.symbol(name);
            for (unsigned tick = 0; entry; ++tick) {
                if (tick > 10) return 1;
                uint32_t next[2]{};
                for (auto *m : {&a, &b}) {
                    if (!hooks(*m, m == &b)) return 2;
                    auto &c = m->cpu;
                    wr_word(&c, target + W::DEBRIS_X, tick < 3 ? tick + 4 : 0);
                    if (!gsp_run_until(&c, entry, kGspBack)) return 2;
                    if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
                    next[m == &b] = slept ? gsp_pop(&c) : 0;
                }
                if (next[0] != next[1] || !same(a,b)) {
                    std::fprintf(stderr, "%s seed %u tick %u status %08x/%08x\n", name, seed, tick,
                                 gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                entry = next[0];
            }
            ++cases;
        }
    }
    std::printf("%u impact emitter cases match\n", cases);
    return 0;
}
