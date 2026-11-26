#include "effect_bench.h"

namespace wwf::game {
bool register_images(const SymbolLookup &, std::string &);
}

int check_bucket()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), request = a.symbol("create_bucket_salt");
    const auto emit = a.symbol("__blk318#salt_from_bucket"), wake = a.symbol("SPECIAL::__blk318.ok2s.wake");
    for (unsigned gate : {0u, 1u, 2u})
        for (unsigned seed = 0; seed < 8; ++seed) {
            uint32_t child = 0;
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state") || !hooks(*m, m == &b)) return 2;
                auto &c = m->cpu;
                c.st_rest &= ~GSP_ST_IE;
                c.r[A13] = owner;
                c.r[A1] = seed & 1 ? 0x8000abcd : 0;
                m->hcount_seed = 0x1234567u + seed;
                wr_long(&c, m->symbol("RAND"), 0x345cfa23u * (1 + seed));
                wr_word(&c, m->symbol("no_debris"), gate == 1);
                wr_word(&c, m->symbol("reduce_bog"), gate == 2);
                wr_word(&c, owner + W::OBJ_XPOSINT, 0x385);
                wr_word(&c, owner + W::OBJ_YPOSINT, 0x31);
                wr_word(&c, owner + W::OBJ_ZPOSINT, 0x429);
                wr_word(&c, owner + W::OBJ_CONTROL, seed & 1 ? eq::display::M_FLIPH : 0);
                wr_word(&c, owner + W::INRING, seed & 2);
                if (!call(&c, request)) return 2;
                if (m == &b && !gsp_native_find(request)->calls) return 2;
                if (!gate) {
                    if (m == &a) child = c.r[A0];
                    if (c.r[A0] != child) return 1;
                }
            }
            if (!same(a, b)) {
                std::fprintf(stderr, "bucket create gate %u seed %u status %08x/%08x\n", gate, seed,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (gate) continue;
            auto entry = emit;
            for (unsigned i = 0; i <= 4; ++i) {
                uint32_t next[2]{};
                for (auto *m : {&a, &b}) {
                    if (!hooks(*m, m == &b)) return 2;
                    if (m == &b && !register_images([&](const char *n){ return m->symbol(n); }, error)) return 2;
                    auto &c = m->cpu;
                    c.r[A13] = child;
                    c.r[A10] = owner;
                    wr_word(&c, owner + W::DEBRIS_X, i == 4 ? 0 : 9 + i);
                    wr_word(&c, owner + W::DEBRIS_Y, 3 - i);
                    if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                    if (m == &b && !gsp_native_find(entry)->calls) return 2;
                    next[m == &b] = slept ? gsp_pop(&c) : 0u;
                }
                if (next[0] != next[1] || !same(a, b)) {
                    std::fprintf(stderr, "bucket seed %u tick %u status %08x/%08x\n", seed, i,
                                 gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                    return 1;
                }
                if (next[0] != (i == 4 ? 0 : wake)) return 2;
                entry = wake;
            }
        }
    return 0;
}
