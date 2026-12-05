#include "../machine_compare.h"
#include "game/getup_meter.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace W = eq::wrestle2_asm;
namespace M = eq::mproc;
using Log = std::vector<std::array<uint32_t,2>>;
Log *errors;
uint32_t boundary;
int diagnostic(gsp_t *c) { errors->push_back({c->r[A1],c->r[A2]}); return 0; }
int sleeping(gsp_t *c) { boundary=gsp_pop(c); c->pc=kGspBack; return 1; }
int exited(gsp_t *c) { boundary=0; c->pc=kGspBack; return 1; }
}

int check_stages()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto initial=a.ram;
    constexpr const char *entries[]={"getup_meter","WRESTLE2::__blk224.norum.wake","slide_offscr",
                                      "WRESTLE2::__blk224.cont.wake","WRESTLE2::__blk224.dont_bother.wake"};
    unsigned cases=0, deaths=0, sprites=0, hints=0, bytes=0, reports=0;
    for (unsigned stage=0; stage<5; ++stage) for (unsigned mode=0; mode<32; ++mode) {
        for (unsigned phase=0; phase<12; ++phase) {
            Log logs[2]; std::vector<int> sound[2];
            uint32_t expected=0;
            for (auto *m : {&a,&b}) {
                m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                const auto index=phase%3, side=mode&1, parent=rd_long(&c,sym("ACTIVE"));
                const auto roster=sym("process_ptrs"), wrestlers=sym("SPRCSTR");
                const auto fighter=wrestlers+index*M::SPRCSIZ, attacker=wrestlers+4*M::SPRCSIZ;
                gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
                for (unsigned i=0;i<32;++i) c.r[i]=0x81926500+i;
                c.r[SP]=eq::sys::STCKST; c.r[A13]=parent; c.r[A12]=parent+M::PRCSIZ-128;
                c.r[A10]=stage==0 ? index : fighter; c.r[A9]=side; c.r[A11]=stage==1 ? index : 0;
                for (unsigned i=0;i<eq::game::NUM_WRES;++i) wr_long(&c,roster+i*32,0);
                wr_long(&c,roster+index*32,fighter); wr_long(&c,roster+4*32,attacker);
                wr_word(&c,fighter+P::PLYRNUM,index); wr_word(&c,fighter+P::PLYR_SIDE,side);
                wr_word(&c,fighter+P::PLYR_TYPE,mode&2 ? 1 : P::PTYPE_PLAYER);
                wr_word(&c,attacker+P::PLYR_TYPE,phase&1 ? P::PTYPE_PLAYER : 1);
                wr_word(&c,attacker+P::PLYR_SIDE,phase&2 ? side : side^1);
                wr_word(&c,sym("royal_rumble"),mode&4);
                wr_word(&c,sym("drone_meters_on"),mode&8);
                wr_word(&c,sym("NUM_OPPS"),phase&4 ? 1 : 2);
                wr_long(&c,fighter+P::WHOHITME,attacker);
                wr_word(&c,attacker+P::COMBO_COUNT,phase==2);
                wr_word(&c,fighter+P::DELAY_METER,phase==3);
                wr_word(&c,fighter+P::PLYRMODE,phase==4 ? P::MODE_DEAD : 0);
                constexpr uint32_t durations[]={0,1,7,19,30,80,120,120,300,5,175,176};
                const auto duration=durations[phase];
                wr_word(&c,fighter+P::GETUP_TIME,duration);
                wr_word(&c,sym("life_data")+index*eq::lifebar_asm::PLT_SIZE+eq::lifebar_asm::PLT_LIFE,mode&2 ? 20 : 21);
                const auto frame=sym("OBJSTR")+8*eq::display::OBSIZ, bar=frame+eq::display::OBSIZ;
                wr_long(&c,parent+W::IPTR_FRAME,frame); wr_long(&c,parent+W::IPTR_GREEN,bar);
                wr_long(&c,frame+eq::display::OXVAL,(90u<<16)+phase);
                wr_long(&c,bar+eq::display::OXVAL,(60u<<16)+3*phase);
                wr_word(&c,parent+W::DISPLAY_VAL,mode&8 ? W::GETUP_SIZE : phase);
                wr_long(&c,fighter+P::METER_PROC,0);
                if (stage==3) c.r[A11]=mode&8 ? 2 : 0;
                if (stage==4) {
                    c.r[A11]=mode&4 ? 250 : 10;
                    wr_long(&c,c.r[A12],mode&2 ? 2 : 1);
                    wr_long(&c,c.r[A12]+32,duration+(phase&1 ? 175 : 176));
                }
                if (mode&16) {
                    wr_long(&c,sym("OFREE"),0);
                    wr_long(&c,sym("FREE"),0);
                }
                const auto free_proc=rd_long(&c,sym("FREE"));
                errors=&logs[m==&b];
                m->user=&sound[m==&b];
                m->sound_byte=[](void *u,int v){static_cast<std::vector<int> *>(u)->push_back(v);};
                if ((m==&b && !register_recovery_meter(sym,error)) ||
                    !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"recovery diagnostic") ||
                    !gsp_native_register(sym("PRCSLP"),1,sleeping,"recovery sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,exited,"recovery exit")) {
                    std::fprintf(stderr,"%s\n",error.c_str()); return 2;
                }
                const auto entry=sym(entries[stage]);
                boundary=~0u;
                if (!gsp_run_until(&c,entry,kGspBack)) {
                    std::fprintf(stderr,"recovery fault at %08x stage %u mode %u phase %u\n",c.fault_pc,stage,mode,phase);
                    return m==&a ? 2 : 1;
                }
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) {
                    if (boundary==~0u) return 2;
                    if (stage==0 && (boundary!=sym(entries[1]) || c.r[A0]!=2)) return 2;
                    expected=boundary;
                    deaths+=stage==1 && !boundary;
                    sprites+=stage==1 && rd_long(&c,fighter+P::METER_PROC)==parent;
                    hints+=stage==4 && free_proc && rd_long(&c,parent)==free_proc;
                } else if (boundary!=expected) {
                    std::fprintf(stderr,"recovery boundary %08x/%08x stage %u mode %u phase %u\n",expected,boundary,stage,mode,phase);
                    return 1;
                }
            }
            if (!machine_comparison::same(a,b) || logs[0]!=logs[1] || sound[0]!=sound[1]) {
                std::fprintf(stderr,"recovery stage %u mode %u phase %u ST %08x/%08x errors %zu/%zu audio %zu/%zu\n",
                             stage,mode,phase,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size(),
                             sound[0].size(),sound[1].size()); return 1;
            }
            ++cases; reports+=unsigned(logs[0].size()); bytes+=unsigned(sound[0].size());
        }
    }
    std::printf("%u recovery stages matched, %u admitted, %u denied, %u hints, %u DCS bytes and %u diagnostics\n",
                cases,sprites,deaths,hints,bytes,reports);
    return sprites && deaths && hints && bytes && reports ? 0 : 2;
}
