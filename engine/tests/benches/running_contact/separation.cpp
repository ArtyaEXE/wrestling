#include "../machine_compare.h"
#include "xlat/eq.h"
namespace wwf::game { bool register_hits(const SymbolLookup &,std::string &); }

int check_separation()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    const auto initial=a.ram;
    unsigned cases=0,hits=0,blocked=0;
    constexpr uint32_t ranges[]={0,1,0xffff,2u<<16,(3u<<16)-1,3u<<16,4u<<16,(5u<<16)-1,
                                 5u<<16,(5u<<16)+1,0x7fffffff,0x80000000};
    for (unsigned id=0;id<9;++id) for (auto delta : ranges) for (unsigned mode=0;mode<32;++mode) {
        for (auto *m : {&a,&b}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
            gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x10);
            for (unsigned reg=0;reg<32;++reg) c.r[reg]=0x81234000+reg;
            const auto base=sym("SPRCSTR"), runner=base+eq::mproc::SPRCSIZ, victim=base;
            const uint32_t origin=mode&2 ? 0x7fff8013 : 0xfffee231;
            wr_long(&c,victim+P::OBJ_ZPOS,origin);
            wr_long(&c,runner+P::OBJ_ZPOS,mode&4 ? origin-delta : origin+delta);
            wr_word(&c,runner+P::WRESTLERNUM,id);
            wr_word(&c,runner+P::GETUP_TIME,mode&8 ? 0xfffd : 0); wr_word(&c,victim+P::GETUP_TIME,mode&16);
            c.r[A10]=runner; c.r[A13]=victim; c.r[SP]=eq::sys::STCKST;
            const auto entry=sym("good_run_hit");
            if (m==&b && !register_hits(sym,error)) return 2;
            if (!call(&c,entry)) return m==&a ? 2 : 1;
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a) {
                const bool expected=id==3 ? !(mode&8) && delta<5u*65536 : delta<3u*65536;
                if (bool(c.c)!=expected) return 2;
                hits+=c.c; blocked+=id==3 && (mode&8);
            }
        }
        if (!machine_comparison::same(a,b)) {
            std::fprintf(stderr,"runner %u delta %08x mode %u flags %08x/%08x\n",id,delta,mode,
                         gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
        }
        ++cases;
    }
    std::printf("%u running collisions matched, %u accepted and %u recovery rejections for Yokozuna\n",cases,hits,blocked);
    return hits && blocked ? 0 : 2;
}
