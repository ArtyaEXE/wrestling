#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_toss_distance()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases = 0;
    for (auto name : {"free_toss_check","fix_bnc_flip"})
        for (unsigned distance : {0u,0xeffffu,0xf0000u,0xf0001u,0u-0xeffffu,0u-0xf0000u,0x80000000u})
            for (unsigned x : {0xffffu,eq::ring::RING_X_CENTER-1,eq::ring::RING_X_CENTER,eq::ring::RING_X_CENTER+1})
                for (unsigned buttons : {0u,eq::game::PLAYER_BLOCK_VAL,eq::game::PLAYER_BLOCK_VAL|1u})
                    for (unsigned mode : {0u,0x10u,0x200u,0xffffu}) {
                        for (auto *m : {&a,&b}) {
                            auto sym = [&](const char *n){return m->symbol(n);};
                            auto &c = m->cpu;
                            gsp_native_clear(); game_ram_bytes = m->ram.data();
                            gsp_set_st(&c, buttons ? 0xf0000030 : 0x30);
                            for (int i = 0; i < 32; ++i) c.r[i] = 0x18abcd00 + i;
                            c.r[SP] = eq::sys::STCKST;
                            const auto w = c.r[A13] = sym("SPRCSTR"), other = w + eq::mproc::SPRCSIZ;
                            wr_word(&c,w + P::ANIMODE,mode); wr_word(&c,w + P::OBJ_CONTROL, mode);
                            wr_word(&c,w + P::CLOSEST_NUM,5); wr_long(&c,sym("process_ptrs") + 5*32,other);
                            wr_long(&c,w + P::OBJ_ZPOS,0x80001234); wr_long(&c,other + P::OBJ_ZPOS,0x80001234 + distance);
                            wr_word(&c,w + P::BUT_VAL_CUR,buttons); wr_word(&c,w + P::OBJ_XPOSINT,x);
                            if (m == &b && !register_anim(sym,error)) return 2;
                            const auto entry = sym(name);
                            if (!call(&c,entry)) return m == &a ? 2 : 1;
                            if (m == &b && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(a,b)) {
                            std::fprintf(stderr,"%s distance %08x X %x controls %x mode %x ST %08x/%08x\n",name,
                                         distance,x,buttons,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u toss range and bounce facing checks matched\n",cases);
    return 0;
}
