#include "../sound_writes.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_confine(const SymbolLookup &,std::string &);
bool register_anim(const SymbolLookup &,std::string &);
}
int check_arena()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace R=eq::ring;
    machine::Machine original,port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto blank=original.ram;
    unsigned rebounds=0, falls=0, clamped=0, rope_sounds=0, cases=0;
    enum Location { bottom, gate, side_rope };
    constexpr auto second = eq::display::TSEC;
    for (auto location : {bottom,gate,side_rope}) for (bool right : {false,true})
        for (int offset : {-5,-4,-1,0,1,4,5}) for (unsigned elapsed : {2*second-1,2*second,2*second+1,3*second-1,3*second,3*second+1}) {
            sound_bench::Output sounds[2];
            for (auto *m : {&original,&port}) {
                m->ram=blank;
                gsp_ram=m->ram.data();
                gsp_native_clear();
                auto sym=[&](const char *n){return m->symbol(n);};
                auto &c=m->cpu;
                gsp_set_st(&c,0x30);
                for (unsigned j=0;j<32;++j) c.r[j]=0;
                const auto me=sym("SPRCSTR"), other=me+eq::mproc::SPRCSIZ;
                c.r[A13]=me;
                c.r[A12]=me+eq::mproc::SPRCSIZ-64;
                c.r[SP]=eq::sys::STCKST;
                sounds[m==&port].attach(*m);
                sound_bench::prepare(*m);
                wr_long(&c,sym("process_ptrs"),me);
                wr_long(&c,sym("process_ptrs")+32,other);
                wr_word(&c,other+P::PLYR_SIDE,1);
                wr_word(&c,sym("PSTATUS"),3);
                const auto health=sym("life_data")+eq::lifebar_asm::PLT_LIFE;
                wr_word(&c,health,99);
                wr_word(&c,me+P::ANI_SPEED,256);
                wr_word(&c,me+P::INRING,location!=side_rope);
                wr_word(&c,me+P::CLOSEST_NUM,1);
                wr_word(&c,me+P::PLYRMODE,location==gate ? P::MODE_RUNNING : P::MODE_NORMAL);
                const int x=location!=bottom ? (right ? 3000 : -1000) : int(R::RING_X_CENTER);
                wr_word(&c,me+P::OBJ_XPOSINT,x);
                wr_word(&c,me+P::OBJ_COLLX1,x-8);
                wr_word(&c,me+P::OBJ_COLLX2,x+8);
                wr_word(&c,me+P::OBJ_ZPOSINT,location!=bottom ? R::RING_Z_CENTER : R::ARENA_BOT+offset);
                wr_word(&c,me+P::FACING_DIR,right ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
                wr_long(&c,sym("PCNT"),40);
                wr_long(&c,me+P::HIT_GATE_TIME,40-elapsed);
                if (location==side_rope) {
                    wr_long(&c,me+P::ATTACH_PROC,other);
                    wr_long(&c,other+P::ATTACH_PROC,me);
                    wr_word(&c,me+P::OBJ_YPOSINT,40);
                    wr_long(&c,me+P::OBJ_XVEL,right ? 0xfffc0000u : 0x40000u);
                    for (unsigned side=0;side<4;++side)
                        wr_long(&c,sym("front_rproc")+side*32,other+(side+1)*eq::mproc::SPRCSIZ);
                }
                const auto entry=sym("confine_wrestler");
                if (m==&port && (!register_confine(sym,error) || !register_anim(sym,error))) return 2;
                if (!call(&c,entry)) return m==&original ? 2 : 1;
                if (m==&port && !gsp_native_find(entry)->calls) return 2;
                if (m==&original) {
                    if (location==side_rope) {
                        if (sounds[0].writes.empty()) return 2;
                        ++rope_sounds;
                    } else if (location==gate) {
                        if (rd_long(&c,me+P::HIT_GATE_TIME)!=40) return 2;
                        if (elapsed<3*eq::display::TSEC) ++falls; else ++rebounds;
                    } else if (offset>0) {
                        if (rd_word(&c,me+P::OBJ_ZPOSINT)!=R::ARENA_BOT) return 2;
                        ++clamped;
                    }
                }
            }
            const auto stack=(eq::sys::STCKST-machine::kRamBase)/8;
            if (!std::equal(original.ram.begin(),original.ram.begin()+stack-256,port.ram.begin()) ||
                !std::equal(original.ram.begin()+stack,original.ram.end(),port.ram.begin()+stack) ||
                sounds[0].writes!=sounds[1].writes) {
                std::fprintf(stderr,"arena location %d right %d offset %d elapsed %u\n",location,right,offset,elapsed);
                return 1;
            }
            ++cases;
        }
    std::printf("%u arena cases, %u bottom clamps, %u gate falls, %u gate rebounds, %u held-rope sounds\n",cases,clamped,falls,rebounds,rope_sounds);
    return clamped && falls && rebounds && rope_sounds ? 0 : 2;
}
