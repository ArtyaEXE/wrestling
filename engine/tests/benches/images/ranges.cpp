#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
bool register_images(const SymbolLookup &, std::string &);
}

int check_ranges()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    constexpr std::array<std::array<unsigned,2>,8> limits{{
        {0,0},{1,1},{0,4},{4,0},{~9u,10},{0x80000000u,0x7fffffffu},{0x7fffffffu,0x80000000u},{~0u,~0u}
    }};
    for (auto initial : {0u,0x12345678u,0x80000001u,~0u}) for (unsigned beam : {0u,1u,31u,511u})
        for (unsigned depth : {0u,32u,160u}) {
            for (auto *m : {&a,&b}) {
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                c.r[SP] = eq::sys::STCKST - depth;
                for (int i = A0; i <= A14; ++i) c.r[i] = initial + i;
                gsp_set_st(&c, 0x30);
                c.c = 1;
                m->hcount_seed = beam;
                wr_long(&c, m->symbol("RAND"), initial);
            }
            for (auto [lo,hi] : limits) for (auto name : {"RNDRNG","RNDRNGS","RNDRNG0"}) {
                for (auto *m : {&a,&b}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    if (m == &b && !register_images(sym,error)) return 2;
                    auto &c = m->cpu;
                    if (!call(&c,sym(name),{{A0,lo},{A1,hi}})) return m == &a ? 2 : 1;
                    if (m == &b && (!gsp_native_find(sym(name)) || !gsp_native_find(sym(name))->calls)) return 2;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr,"%s seed %08x beam %u SP offset %u bounds %08x..%08x ST %08x/%08x\n",
                                 name,initial,beam,depth,lo,hi,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
            }
        }

    unsigned explicit_draws = 0;
    for (unsigned offset : {32u, 48u, 64u, 160u})
        for (unsigned width : {16u, 31u, 32u})
            for (unsigned maximum : {0u, 7u, 0x80000000u, ~0u}) {
                const auto start = eq::sys::STCKST;
                const auto seed = 0x6d9b4173u;
                for (auto *m : {&a,&b}) {
                    auto &c = m->cpu;
                    game_ram_bytes = m->ram.data();
                    gsp_set_st(&c, 0x30);
                    c.fs[1] = width;
                    c.r[SP] = start;
                    c.r[A0] = maximum;
                    wr_long(&c, m->symbol("RAND"), seed);
                    m->hcount_seed = 31;
                }
                // The original already has the preceding words below SP when the CALL adds its own.
                gsp_native_clear();
                game_ram_bytes = a.ram.data();
                a.cpu.r[SP] -= offset - 32;
                if (!call(&a.cpu, a.symbol("RNDRNG0")) || a.cpu.r[SP] != start - (offset - 32)) return 2;
                a.cpu.r[SP] = start;

                const auto entry = b.cpu;
                game_ram_bytes = b.ram.data();
                if (draw_zero_to(&b.cpu, maximum, offset) != a.cpu.r[A0] || !machine_comparison::same(a,b)) {
                    std::fprintf(stderr, "explicit RNDRNG0 offset %u width %u maximum %08x\n", offset, width, maximum);
                    return 1;
                }
                const auto rand = b.symbol("RAND");
                const auto expected_seed = rd_long(&b.cpu, rand);
                const auto successful = b.cpu;
                b.cpu = entry;
                wr_long(&b.cpu, rand, seed);
                b.hcount_seed = 31;
                draw_zero_to(&b.cpu, maximum, offset + 32);
                if (rd_long(&b.cpu, rand) == expected_seed) return 1;
                b.cpu = successful;
                wr_long(&b.cpu, rand, expected_seed);
                ++explicit_draws;
            }
    std::printf("%u explicit RNG offsets matched; each wrong offset changed the seed\n", explicit_draws);
    return 0;
}
