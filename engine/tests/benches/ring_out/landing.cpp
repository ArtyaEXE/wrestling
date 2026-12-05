#include "../sound_writes.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_anim(const SymbolLookup &,std::string &);
bool register_ring_out(const SymbolLookup &,std::string &);
}
namespace {
uint32_t wake;
int sleeping(gsp_t *c) { wake=gsp_pop(c); c->pc=kGspBack; return 1; }
int finished(gsp_t *c) { wake=0; c->pc=kGspBack; return 1; }
}
int check_landing()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace M=eq::mproc;
    namespace L=eq::lifebar_asm;
    machine::Machine orig,port;
    std::string error;
    if (!orig.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto blank=orig.ram;
    unsigned waits=0,survivors=0,cases=0;
    for (unsigned player : {0u,1u}) for (unsigned health : {10u,95u,120u,128u,139u,150u,200u})
        for (int altitude : {-1,0,1}) {
            sound_bench::Output audio[2];
            uint32_t original_wake=0;
            for (auto *m : {&orig,&port}) {
                gsp_native_clear();
                m->ram=blank;
                game_ram_bytes=m->ram.data();
                auto &c=m->cpu;
                auto sym=[&](const char *n){return m->symbol(n);};
                for (unsigned i=0;i<32;++i) c.r[i]=0;
                gsp_set_st(&c,0x30);
                c.r[SP]=eq::sys::STCKST;
                auto base=sym("SPRCSTR");
                c.r[A13]=base+2*M::SPRCSIZ;
                c.r[A12]=c.r[A13]+M::SPRCSIZ-128;
                c.r[A9]=base+player*M::SPRCSIZ;
                audio[m==&port].attach(*m);
                sound_bench::prepare(*m);
                for (unsigned side=0;side<2;++side) {
                    const auto w=base+side*M::SPRCSIZ;
                    wr_long(&c,sym("process_ptrs")+32*side,w);
                    wr_word(&c,w+P::PLYRNUM,side);
                    wr_word(&c,w+P::PLYR_SIDE,side);
                    wr_word(&c,w+P::WRESTLERNUM,side);
                    wr_word(&c,w+P::GROUND_Y,20);
                    wr_word(&c,w+P::OBJ_YPOSINT,20+altitude);
                    wr_word(&c,w+P::PLYRMODE,P::MODE_NORMAL);
                    wr_long(&c,w+P::WHOHITME,base+(1-side)*M::SPRCSIZ);
                }
                wr_word(&c,sym("PSTATUS"),3);
                wr_word(&c,sym("DAM_MULT"),1);
                wr_long(&c,sym("speed_adjustment"),65536);
                const auto life=sym("life_data")+player*L::PLT_SIZE+L::PLT_LIFE;
                wr_word(&c,life,health);
                const auto entry=sym("kill_when_hit_ground");
                if ((m==&port && (!register_anim(sym,error) || !register_ring_out(sym,error))) ||
                    !gsp_native_register(sym("PRCSLP"),1,sleeping,"record next tick") ||
                    !gsp_native_register(sym("SUCIDE"),1,finished,"record termination")) return 2;
                if (!gsp_run_until(&c,entry,kGspBack)) {
                    std::fprintf(stderr,"landing fault %08x %s, health %u altitude %d\n",c.fault_pc,c.fault?c.fault:"?",health,altitude);
                    return m==&orig ? 2 : 1;
                }
                const auto left=rd_word(&c,life);
                if ((altitude ? left!=health : left>=health) || bool(wake)!=bool(altitude)) {
                    std::fprintf(stderr,"ring out player %u initial %u altitude %d result %u\n",player,health,altitude,left);
                    return m==&orig ? 2 : 1;
                }
                if (m==&orig) { original_wake=wake; waits+=bool(wake); survivors+=!altitude && left>0; }
                else if (wake!=original_wake || !gsp_native_find(entry)->calls) {
                    std::fprintf(stderr,"landing continuation %08x/%08x health %u altitude %d native calls %llu\n",
                                 original_wake,wake,health,altitude,(unsigned long long)gsp_native_find(entry)->calls);
                    return 1;
                }
            }
            const auto stack=(eq::sys::STCKST-machine::kRamBase)/8;
            if (!std::equal(orig.ram.begin(),orig.ram.begin()+stack-256,port.ram.begin()) ||
                !std::equal(orig.ram.begin()+stack,orig.ram.end(),port.ram.begin()+stack) ||
                audio[0].writes!=audio[1].writes) {
                const auto diff=std::mismatch(orig.ram.begin(),orig.ram.begin()+stack-256,port.ram.begin());
                std::fprintf(stderr,"landing player %u health %u altitude %d first RAM %08x sound counts %zu/%zu\n",
                             player,health,altitude,unsigned(machine::kRamBase+8*(diff.first-orig.ram.begin())),
                             audio[0].writes.size(),audio[1].writes.size());
                return 1;
            }
            ++cases;
        }
    std::printf("%u ring-out landings and adjacent heights, %u waits, %u nonfatal landings\n",cases,waits,survivors);
    return waits && survivors ? 0 : 2;
}
