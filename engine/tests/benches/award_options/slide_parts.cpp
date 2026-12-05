#include "../machine_compare.h"
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int done(gsp_t *c) { resume = 0; c->pc = kGspBack; return 1; }
}

int check_slide_parts()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned calls = 0, phases = 0;
    for (std::string name : {"MOVE_THIS_PART","MOVE_BARS","MOVE_THIS","ZIP_HIM_ON"})
        for (unsigned mask=0; mask<8; ++mask) for (unsigned dest : {0u,3u,0xfffffff7u,0x80000001u,0x1100000u}) {
            const bool process = name=="ZIP_HIM_ON";
            for (auto *m : {&a,&b}) {
                auto sym = [&](const char *n){return m->symbol(n);};
                auto &c = m->cpu; game_ram_bytes = m->ram.data();
                gsp_set_st(&c,0xf0000030);
                for (int i=0; i<32; ++i) c.r[i] = 0x54200123+i;
                c.r[SP]=eq::sys::STCKST; c.r[A12]=c.r[SP]-0x4800; c.r[A13]=sym("PRCSTR");
                wr_long(&c,c.r[A12],sym("SUCIDE"));
                for (unsigned i=0; i<4; ++i) {
                    const auto sprite = sym("OBJSTR")+i*eq::display::OBSIZ;
                    wr_long(&c,sprite+eq::display::OXVAL,0x1000001u + 0xc0000003u*i);
                    c.r[A8+i] = !process && i && !(mask & (1u<<(i-1))) ? 0 : sprite;
                }
                c.r[A0] = dest;
                const auto data = c.r[A13]+eq::mproc::PDATA;
                wr_long(&c,data+0x120,dest);
                wr_long(&c,data+0x100,mask&1 ? dest+1 : 0);
                wr_long(&c,data+0x140,mask&2 ? dest-1 : 0);
            }
            auto entry=a.symbol(name.c_str());
            unsigned ticks=0;
            do {
                uint32_t expected=0;
                for (auto *m : {&a,&b}) {
                    auto sym = [&](const char *n){return m->symbol(n);};
                    gsp_native_clear(); game_ram_bytes=m->ram.data();
                    if ((m==&b && !register_message_motion(sym,error)) || !gsp_native_register(sym("PRCSLP"),1,pause,"sleep") ||
                        !gsp_native_register(sym("SUCIDE"),1,done,"return target")) return 2;
                    if (!(process ? gsp_run_until(&m->cpu,entry,kGspBack) : call(&m->cpu,entry))) return m==&a ? 2 : 1;
                    if (m==&a) expected=process ? resume : 0;
                    else if ((process && resume != expected) || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
                }
                if (!machine_comparison::same(a,b)) {
                    std::fprintf(stderr,"%s mask %u dest %08x step %u ST %08x/%08x\n",name.c_str(),mask,dest,ticks,
                                 gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
                entry=expected; ++ticks;
            } while (entry && ticks<26);
            if (entry || ticks!=(process ? 25u : 1u)) return 2;
            ++calls; phases+=ticks;
        }
    std::printf("%u message slides matched at %u process boundaries and returns\n",calls,phases);
    return 0;
}
