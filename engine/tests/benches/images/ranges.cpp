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
                gsp_ram = m->ram.data();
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
                    gsp_ram = m->ram.data();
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
    return 0;
}
