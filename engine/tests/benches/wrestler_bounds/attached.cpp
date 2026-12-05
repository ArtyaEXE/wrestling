#include "../machine_compare.h"
#include "game/arena_bounds.h"
#include "xlat/eq.h"
namespace wwf::game { bool register_confine(const SymbolLookup &,std::string &); }

int check_attached()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace I=eq::sys;
    machine::Machine a,b,task; std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !task.init("../../xlat",error)) return 2;
    const auto initial=a.ram;
    unsigned cases=0,boxes=0,clamps=0;
    for (unsigned mode=0;mode<128;++mode) for (unsigned phase=0;phase<19;++phase) {
        for (auto *m : {&a,&b,&task}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
            gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
            for (unsigned reg=0;reg<32;++reg) c.r[reg]=0x817b4300+reg;
            const auto base=sym("SPRCSTR"),frame=sym("OBJSTR");
            const uint32_t present=phase==0 ? 0 : phase==1 ? 127 : (1u<<(phase%7))|(1u<<((phase+2)%7));
            const uint32_t holding=mode&2 ? 127u : 0x53u;
            const int ring_z=(eq::ring::RING_TOP+eq::ring::RING_BOT)/2;
            for (unsigned i=0;i<eq::game::NUM_WRES;++i) {
                const auto w=base+i*eq::mproc::SPRCSIZ, held=base+((i+1)%7)*eq::mproc::SPRCSIZ;
                wr_long(&c,sym("process_ptrs")+32*i,(present & (1u<<i)) ? w : 0);
                wr_long(&c,w+P::ATTACH_PROC,(holding & (1u<<i)) ? held : 0);
                wr_long(&c,w+P::CUR_FRAME,frame); wr_word(&c,w+P::OBJ_COLLX1,0x9752);
                wr_word(&c,w+P::OBJ_CONTROL,mode&4 ? eq::display::M_FLIPH : 0);
                wr_word(&c,w+P::ANIMODE,mode&8 ? 1u<<eq::anim::MODE_NOCONFINE_BIT : 0);
                constexpr unsigned states[]={P::MODE_ATTACHED,P::MODE_RUNNING,P::MODE_ONGROUND,P::MODE_NORMAL};
                wr_word(&c,w+P::PLYRMODE,states[(phase+i)%4]); wr_word(&c,w+P::INRING,mode&64 ? 1 : 0);
                const auto left=gsp_sext(rd_word(&c,sym("vln_left_rope")),16);
                const auto right=gsp_sext(rd_word(&c,sym("vln_right_rope")+32),16);
                const auto x=mode&16 ? left-52 : mode&32 ? right+52 : (left+right)/2;
                wr_word(&c,w+P::OBJ_XPOSINT,x+i); wr_word(&c,w+P::OBJ_ZPOSINT,ring_z);
                wr_word(&c,w+P::GROUND_Y,9); wr_word(&c,w+P::OBJ_YPOSINT,phase&2 ? 13 : 9);
            }
            wr_word(&c,frame+I::IANI3X,phase-9); wr_word(&c,frame+I::IANI3Y,0x7ff5);
            wr_word(&c,frame+I::IANI3Z,21); wr_word(&c,frame+I::IANI3ID,0xfff7);
            c.r[SP]=eq::sys::STCKST;
            if (m!=&a && !register_confine(sym,error)) return 2;
            if (m==&task) {
                const auto owner = c.r[A13];
                if (!update_grapple_bounds(&c) || c.r[A13] != owner || c.r[SP] != eq::sys::STCKST)
                    return 1;
                continue;
            }
            const auto entry=sym("final_confine");
            if (!call(&c,entry)) { std::fprintf(stderr,"bounds fault %08x mode %u phase %u\n",c.fault_pc,mode,phase); return m==&a ? 2 : 1; }
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
            if (m==&a) for (unsigned i=0;i<eq::game::NUM_WRES;++i) {
                const auto w=base+i*eq::mproc::SPRCSIZ;
                const bool rebuilt=gsp_rd(&c,w+P::OBJ_COLLX1,16)!=0x9752;
                if (rebuilt!=bool((present&holding)&(1u<<i))) return 2;
                boxes+=rebuilt; clamps+=bool(rd_word(&c,w+P::CAN_MOVE_DIR));
            }
        }
        if (!machine_comparison::same(a,b)) {
            std::fprintf(stderr,"bounds mode %u phase %u ST %08x/%08x\n",mode,phase,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
        }
        // Only the original caller consumes the scratch outputs and flags.
        if (!machine_comparison::same(a,task,256,UINT32_MAX,0)) {
            std::fprintf(stderr,"scheduled bounds mode %u phase %u\n",mode,phase);
            return 1;
        }
        ++cases;
    }
    std::printf("%u attached-wrestler passes matched through both paths, %u boxes rebuilt, %u blocked directions\n",cases,boxes,clamps);
    return boxes && clamps ? 0 : 2;
}
