#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_images(const SymbolLookup &, std::string &);
}

int check_chance()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    unsigned runs = 0, outcomes = 0;
    for (unsigned seed : {0u, 7u, 0x12345678u, ~0u})
        for (unsigned beam : {0u, 42u, 511u})
            for (unsigned width : {16u, 31u, 32u})
                for (unsigned depth : {0u, 96u}) {
                    auto prepare = [&](machine::Machine &m, unsigned threshold) {
                        auto &c = m.cpu;
                        gsp_native_clear();
                        game_ram_bytes = m.ram.data();
                        gsp_set_st(&c, 0xf0000030);
                        c.fs[1] = width;
                        for (unsigned i = 0; i < 32; ++i) c.r[i] = seed + i * 19;
                        c.r[SP] = eq::sys::STCKST - depth;
                        c.r[A0] = threshold;
                        m.hcount_seed = beam;
                        wr_long(&c, m.symbol("RAND"), seed);
                    };
                    const auto entry = a.symbol("RNDPER");
                    prepare(a, 0);
                    if (!call(&a.cpu, entry)) return 2;
                    const auto roll = a.cpu.r[A0];
                    for (unsigned threshold : {roll - 1, roll, roll + 1, 100u, 500u, 1000u, ~0u}) {
                        for (auto *m : {&a, &b}) {
                            prepare(*m, threshold);
                            auto sym = [&](const char *n) { return m->symbol(n); };
                            if (m == &b && !register_images(sym, error)) return 2;
                            if (!call(&m->cpu, entry)) return m == &a ? 2 : 1;
                            if (m == &b && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(a,b)) {
                            std::fprintf(stderr, "RNDPER seed %08x beam %u threshold %u width %u depth %u\n",
                                         seed, beam, threshold, width, depth);
                            return 1;
                        }
                        outcomes |= 1u << (a.cpu.c ? 0 : a.cpu.z ? 1 : 2);
                        ++runs;
                    }
                }
    std::printf("%u random threshold queries matched including equality\n", runs);
    return outcomes == 7 ? 0 : 2;
}
