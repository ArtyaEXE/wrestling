#include "effect_bench.h"
#include <vector>

namespace {
std::vector<uint32_t> sounds;
int observe_sound(gsp_t *c)
{
    sounds.push_back(c->r[wwf::game::A0]);
    return 0; // Continue through the real sound routine after recording its argument.
}
}
int check_debris_emitter()
{
    using namespace particle_bench;
    namespace W = eq::plyr;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    const auto owner = a.symbol("SPRCSTR"), parent = owner + 2 * eq::mproc::SPRCSIZ;
    const auto start = a.symbol("react_debris"), wake = a.symbol("__blk1089#skp");
    for (unsigned preset = 0; preset < 8; ++preset) for (unsigned gate : {0u, 1u, 2u, 3u, 4u}) {
        const unsigned count = gate == 2 ? 30 : (gate == 3 ? 29 : 1);
        const unsigned wrestler[] = {0, 1, 2, 3, 4, 5, 6, 8};
        for (auto *m : {&a, &b}) {
            if (!m->load_state("ladder.state") || !hooks(*m, false)) return 2;
            auto &c = m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A11] = owner;
            c.r[A13] = parent;
            c.r[A8] = c.r[SP] - 0x2000;
            wr_word(&c, c.r[A8], gate == 1 ? 0 : 1001);
            wr_word(&c, c.r[A8] + 16, preset);
            wr_word(&c, owner + W::WRESTLERNUM, wrestler[preset]);
            wr_long(&c, owner + W::ANIBASE, gate == 3 ? m->symbol("und_4_pin2_anim") : 0);
            wr_word(&c, m->symbol("debris_count"), count);
            const auto random = m->symbol("RAND");
            wr_long(&c, random, 0x7601abcdu * (1 + preset));
            if (gate == 4) {
                // Replay the same draw at precisely the rejection threshold.
                const auto before = c;
                const auto seed = m->hcount_seed, value = rd_long(&c, random);
                if (!call(&c, m->symbol("RNDPER"))) return 2;
                const auto threshold = c.r[A0];
                c = before;
                m->hcount_seed = seed;
                wr_long(&c, random, value);
                wr_word(&c, c.r[A8], threshold);
            }
        }
        auto entry = start;
        for (unsigned tick = 0; ; ++tick) {
            uint32_t next[2]{};
            std::vector<uint32_t> expected_sounds;
            for (auto *m : {&a, &b}) {
                auto sym = [&](const char *name) { return m->symbol(name); };
                if (!hooks(*m, false) || (m == &b && !register_particle_debris(sym, error)) ||
                    !gsp_native_register(sym("triple_sound"), 1, observe_sound, "observe sound")) return 2;
                sounds.clear();
                auto &c = m->cpu;
                if (!gsp_run_until(&c, entry, kGspBack)) return m == &a ? 2 : 1;
                next[m == &b] = slept ? gsp_pop(&c) : 0u;
                if (m == &a) expected_sounds = sounds;
                else if (sounds != expected_sounds) return 1;
                if (m == &b && (!gsp_native_find(entry) || !gsp_native_find(entry)->calls)) return 2;
            }
            if (next[0] != next[1] || !same(a, b)) {
                std::fprintf(stderr, "debris preset %u gate %u tick %u status %08x/%08x\n", preset, gate, tick,
                             gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
                return 1;
            }
            if (!next[0]) break;
            if (next[0] != wake || tick >= 8) return 2;
            entry = wake;
        }
    }
    return 0;
}
