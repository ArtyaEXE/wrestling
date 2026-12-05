#include "../machine_compare.h"
#include "xlat/eq.h"
namespace wwf::game { bool register_anim(const SymbolLookup &,std::string &); }
namespace {
uint32_t handler;
unsigned visits;
void observe(gsp_t *c, void *) { if (c->pc == handler) ++visits; }
int finish(gsp_t *c) { c->budget=0; return 1; }
}

int check_motion()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace N=eq::anim;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto initial=original.ram;
    constexpr uint32_t register_seed = 0x1e473a00u;
    unsigned cases=0, across=0, predicted=0, stationary=0;
    for (unsigned id : {8,39,96}) for (unsigned mode=0; mode<128; ++mode)
    for (unsigned pose=0; pose<9; ++pose) {
        for (auto *m : {&original,&port}) {
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto &c=m->cpu; auto sym=[&](const char *name){return m->symbol(name);};
            gsp_set_st(&c,pose&1 ? 0xf0000030 : 0x30);
            for (unsigned reg=0; reg<32; ++reg) c.r[reg]=register_seed+reg;
            const auto fighter=sym("SPRCSTR"), other=fighter+eq::mproc::SPRCSIZ;
            const auto script=sym("OBJSTR"), image=script+1024;
            const auto pixel=[](int v,uint32_t fraction=0){return (uint32_t(v)<<16)+fraction;};
            const uint32_t ticks=1+(pose*3+mode)%17, span=mode&1 ? 610 : 100;
            const auto own_x=pixel(400+(mode&4 ? span : 0),0x5381), opp_x=pixel(402+(mode&4 ? 0 : span),0x2810);
            const auto y=mode&32 ? 177 : 84;
            const auto shooter=mode&64 ? 0x80000001u : pixel(3,0x1020);
            wr_word(&c,fighter+P::WRESTLERNUM,pose); wr_word(&c,other+P::WRESTLERNUM,8-pose);
            wr_word(&c,other+P::PLYRMODE,pose%4 ? P::MODE_NORMAL : P::MODE_RUNNING);
            wr_word(&c,fighter+P::CLOSEST_NUM,pose%7); wr_long(&c,sym("process_ptrs")+32*(pose%7),other);
            wr_long(&c,fighter+P::OBJ_XPOS,own_x); wr_long(&c,other+P::OBJ_XPOS,opp_x);
            wr_long(&c,fighter+P::OBJ_ZPOS,pixel(80+pose,0x71a3)); wr_long(&c,other+P::OBJ_ZPOS,pixel(46-2*pose,0x19ac));
            wr_long(&c,fighter+P::OBJ_YPOS,pixel(y,0x5021)); wr_long(&c,other+P::OBJ_YPOS,pixel(70+pose,0x3913));
            wr_word(&c,fighter+P::GROUND_Y,81); wr_word(&c,other+P::GROUND_Y,80);
            wr_long(&c,fighter+P::OBJ_GRAVITY,0x9200); wr_long(&c,fighter+P::OBJ_XVEL,shooter);
            wr_long(&c,other+P::OBJ_XVEL,mode&2 ? pixel(-2,0x81a2):pixel(3,0x13af));
            wr_long(&c,other+P::OBJ_ZVEL,pixel(-1,0x4523));
            wr_long(&c,other+P::OBJ_YVEL,pose%3==0 ? 0 : pose%3==1 ? pixel(3) : pixel(-3));
            wr_word(&c,fighter+P::OBJ_CONTROL,mode&1 ? eq::display::M_FLIPH : 0);
            wr_word(&c,other+P::OBJ_CONTROL,mode&2 ? eq::display::M_FLIPH : 0);
            wr_word(&c,fighter+P::INRING,mode&8 ? 1 : 0); wr_word(&c,other+P::INRING,0);
            wr_word(&c,fighter+P::ANIMODE,mode&16 ? 1u<<N::MODE_NOGRAVITY_BIT : 0);
            wr_word(&c,fighter+P::FACING_DIR,mode&4 ? eq::game::MOVE_LEFT : eq::game::MOVE_RIGHT);
            wr_word(&c,fighter+P::TGT_XOFF,pose%3 ? 90+pose : -32);
            wr_word(&c,fighter+P::TGT_YOFF,pose*3-12); wr_word(&c,fighter+P::TGT_ZOFF,17-pose);
            wr_word(&c,fighter+P::ANI_SPEED,256);
            wr_long(&c,sym("oppx"),0x13a5);
            c.r[A4]=script; c.r[A10]=fighter+(mode&1 ? P::ANIMODE : P::ANIMODE2);
            c.r[A13]=fighter; c.r[SP]=eq::sys::STCKST;
            uint32_t pos=script;
            auto word=[&](uint32_t val){wr_word(&c,pos,val);pos+=16;};
            auto wide=[&](uint32_t val){wr_long(&c,pos,val);pos+=32;};
            word(0x8000|id); word(id==39 && !pose ? 0 : ticks);
            const uint32_t part=pose%3==0 ? 0xffff : pose%3==1 ? pose%5 : ((id==8 ? P::TGT_GROUND : 0) | (pose%5));
            if (id==8) {
                word(mode&16 ? -1 : (pose%2 ? 2400 : 13)); word(mode&32 ? -1 : 18); word(mode&64 ? -1 : 4);
                wide(mode&4 ? pixel(15) : pixel(1,0x5b10)); word(part);
            } else if (id==39) word(pose%3 ? 19 : 1350);
            else { wide(shooter); word(24); word(part); }
            word(pose*5-8); word(4-pose); word(pose-3); word(6); wide(image); wr_long(&c,image,0x73417012);
            if (m==&port && !register_anim(sym,error)) return 2;
            const auto end=sym("PRCSLP"); handler=rd_long(&c,sym("__blk185#ani_commands")+32*id);
            if (!handler || !gsp_native_register(end,1,finish,"animation motion return")) return 2;
            visits=0; c.trace=observe; c.pc=sym("_next_command1"); gsp_push(&c,end); gsp_run(&c,15000); c.trace=nullptr;
            if (c.stop || c.pc!=end || visits!=(m==&original ? 1u : 0u)) {
                std::fprintf(stderr,"motion %u mode %u pose %u visits %u fault %08x\n",id,mode,pose,visits,c.fault_pc);
                return m==&original ? 2 : 1;
            }
            if (m==&original) {
                across+=id==8 && (mode&8) && rd_long(&c,fighter+P::OBJ_YVEL)==pixel(5);
                predicted+=rd_long(&c,sym("oppx"))!=0x13a5;
                stationary+=id==96 && rd_long(&c,fighter+P::OBJ_XVEL)==shooter && (mode&8);
            }
        }
        // LEAPATOPP publishes the projected height in A3 for the sound diagnostic.
        // The other motion scratch registers stay untouched by the direct cursor.
        uint32_t scratch = 0;
        for (unsigned reg : {A2, A3, A5, A6, A7, A8, A9, A11}) {
            if (id == 8 && reg == A3) continue;
            if (port.cpu.r[reg] != register_seed + reg) {
                std::fprintf(stderr, "motion %u mode %u pose %u wrote scratch register %u\n", id, mode, pose, reg);
                return 1;
            }
            scratch |= 1u << reg;
        }
        if (!machine_comparison::same(original,port,256,scratch)) {
            std::fprintf(stderr,"motion %u mode %u pose %u flags %08x/%08x\n",id,mode,pose,gsp_get_st(&original.cpu),gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u motion scripts matched, %u projections, %u jumps across the ropes, %u slides kept their speed\n",cases,predicted,across,stationary);
    return across && predicted && stationary ? 0 : 2;
}
