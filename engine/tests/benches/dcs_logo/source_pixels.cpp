#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_dcs_logo(const SymbolLookup &, std::string &);
}

int check_source_pixels()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (const char *name : {"SETUP_TWO_PIX","SETUP_ALL_PIX1","SETUP_ALL_PIX2"})
        for (unsigned offset : {0u,1u,5u,7u,15u,29u}) for (unsigned stride : {20u,71u,930u,2790u})
            for (auto pattern : {0u,0xffffffffu,0xe31a65b4u}) {
                for (auto *m : {&a,&b}) {
                    gsp_native_clear();
                    game_ram_bytes = m->ram.data();
                    auto &c = m->cpu;
                    auto sym = [&](const char *s){ return m->symbol(s); };
                    gsp_set_st(&c, 0x30);
                    c.c = c.v = c.n = 1;
                    c.r[SP] = eq::sys::STCKST;
                    c.r[A2] = sym("DCS_BIT_TABLE");
                    c.r[A8] = c.r[SP] - 0x8000 + offset;
                    c.r[A6] = stride;
                    c.r[A14] = c.r[A8] + 10;
                    for (unsigned pos = 0; pos < stride*2 + 64; pos += 32)
                        wr_long(&c, c.r[A8] + pos, pattern ? pattern ^ (pos*0x7541u) : 0);
                    if (m == &b && !register_dcs_logo(sym,error)) return 2;
                    auto pc = sym(name);
                    if (!call(&c, pc)) return m == &a ? 2 : 1;
                    if (m == &b && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr, "%s offset %u stride %u pattern %08x status %08x/%08x\n",
                                 name,offset,stride,pattern,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
            }
    return 0;
}
