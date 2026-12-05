#include "../machine_compare.h"
#include "game/powerup_codes.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
struct Code { const char *entry; std::array<unsigned,5> inputs, labels; };
constexpr Code codes[]={
    {"no_block_powerup_check",{2,2,2},{416,418,420}},
    {"move_names_powerup_check",{1,1,1,1},{425,427,429,431}},
    {"hyper_match_powerup_check",{128,1,1,2},{439,441,443,445}},
    {"combos_powerup_check",{256,1,4},{450,452,454}},
    {"ring_out_powerup_check",{64,1,8,2},{459,461,463,465}},
    {"no_ring_powerup_check",{32,256,64,128},{470,472,474,476}},
    {"buddy_mode_powerup_check",{2,2,2,2,2},{482,484,486,488,490}}
};
uint32_t next_wake;
int sleeping(gsp_t *c) { next_wake=gsp_pop(c); c->pc=kGspBack; return 1; }
int ended(gsp_t *c) { next_wake=0; c->pc=kGspBack; return 1; }
}

int check_codes()
{
    machine::Machine orig,port;
    std::string error;
    if (!orig.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto initial=orig.ram;
    unsigned cases=0,requests=0,restarts=0;
    for (const auto &code : codes) for (unsigned step=0;step<=5;++step) {
        if (step && !code.labels[step-1]) break;
        for (unsigned mode=0;mode<128;++mode) {
            uint32_t expected=0;
            for (auto *m : {&orig,&port}) {
                m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *name){return m->symbol(name);};
                const unsigned side=mode&1;
                gsp_set_st(&c,mode&2 ? 0xf0000030 : 0x30);
                for (unsigned reg=0;reg<32;++reg) c.r[reg]=0x12456000+reg;
                c.r[A8]=side; c.r[SP]=eq::sys::STCKST;
                const uint32_t times[]={0,1,2,106};
                c.r[A11]=times[(mode>>2)&3]; c.r[A13]=sym("SPRCSTR");
                wr_word(&c,sym("royal_rumble"),(mode>>4)&1);
                wr_word(&c,sym("buddy_mode_checked"),(mode>>5)&1);
                wr_long(&c,sym("p1powerup_request"),0x80000100); wr_long(&c,sym("p2powerup_request"),0x40000200);
                auto input=step ? code.inputs[step-1] : 0;
                if (mode&64) input=mode&2 ? 0 : input^0x81;
                const auto switches=sym("switches_down");
                for (unsigned pad=0;pad<2;++pad) {
                    const unsigned bits=pad==side ? input : (input^0x1ff);
                    auto offset=[&](const char *name){return switches+rd_word(&c,sym(name)+16*pad);};
                    gsp_wr(&c,offset("joy_offs"),4,bits>>5);
                    gsp_wr(&c,offset("but_offs"),3,bits);
                    gsp_wr(&c,offset("but_offs2")+3,2,bits>>3);
                }
                const auto wake_name=[](unsigned n){return "AWARD::lp?"+std::to_string(n)+".wake";};
                const auto entry=step ? sym(wake_name(code.labels[step-1]).c_str()) : sym(code.entry);
                if (!entry || (m==&port && !register_powerup_codes(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,sleeping,"end of tick") ||
                    !gsp_native_register(sym("SUCIDE"),1,ended,"end of watcher")) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
                next_wake=1;
                if (!gsp_run_until(&c,entry,kGspBack)) return m==&orig ? 2 : 1;
                if (m==&orig) {
                    expected=next_wake;
                    requests+=rd_long(&c,sym("p1powerup_request")+32*side)!=(side ? 0x40000200 : 0x80000100);
                    restarts+=step>1 && next_wake==sym(wake_name(code.labels[0]).c_str());
                } else if (next_wake!=expected || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(orig,port)) {
                std::fprintf(stderr,"%s step %u mode %u flags %08x/%08x\n",code.entry,step,mode,gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u powerup code boundaries matched, %u requests and %u deadline restarts\n",cases,requests,restarts);
    return requests && restarts ? 0 : 2;
}
