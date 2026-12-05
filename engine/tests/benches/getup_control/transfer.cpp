#include "../machine_compare.h"
#include "game/getup_meter.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace game;
}

int check_transfer()
{
    machine::Machine original, port, task;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error) || !task.init("../../xlat",error) ||
        !original.load_state("ladder.state") || !port.load_state("ladder.state") ||
        !task.load_state("ladder.state")) return 2;
    const auto baseline = original.ram;
    unsigned cases = 0, transfers = 0, extensions = 0;
    for (auto name : {"ditch_getup_meter","ditch_getup_meter_a9","inc_getup_time"}) {
        const bool hide_other = std::string(name)=="ditch_getup_meter_a9";
        const bool extend = std::string(name)=="inc_getup_time";
        for (uint32_t time : {0u,1u,19u,20u,21u,120u,0x7fffu,0x8000u,0xffffu})
            for (unsigned mode = 0; mode < 32; ++mode) {
                for (auto *m : {&original,&port,&task}) {
                    if (m==&task && extend) continue;
                    m->ram = baseline; game_ram_bytes = m->ram.data(); gsp_native_clear();
                    auto &c = m->cpu;
                    auto sym = [&](const char *n){ return m->symbol(n); };
                    auto own = sym("SPRCSTR"), other = own + eq::mproc::SPRCSIZ;
                    auto target = mode&1 ? sym("PRCSTR") : other + eq::mproc::SPRCSIZ;
                    const auto wrestler = hide_other ? other : own;
                    gsp_set_st(&c,(mode&2 ? 0x30u : 0x10u) | (mode&16 ? 0xf0000000u : 0));
                    for (unsigned i=0; i<32; ++i) c.r[i]=0x91268400u+i;
                    c.r[SP]=eq::sys::STCKST; c.r[A12]=own+eq::mproc::SPRCSIZ-64;
                    c.r[A0]=mode&16 ? 0xfffffff0u : 23; c.r[A13]=own; c.r[A9]=other;
                    wr_word(&c,wrestler+eq::plyr::GETUP_TIME,time);
                    wr_word(&c,wrestler+eq::plyr::PLYR_DIZZY,mode&4);
                    wr_long(&c,wrestler+eq::plyr::METER_PROC,mode&8 ? target : 0);
                    for (unsigned i=0;i<3;++i) wr_long(&c,target+eq::mproc::PA8-i*32,0x92103020u+32*i);
                    wr_long(&c,target+eq::mproc::PWAKE,sym("SUCIDE"));
                    const auto entry=sym(name);
                    if (m!=&original && !register_getup_control(sym,error)) return 2;
                    if (m==&task) {
                        if (!withdraw_wrestler_meter(&c,wrestler,false)) return 1;
                        continue;
                    }
                    if (!call(&c,entry)) return m==&original ? 2 : 1;
                    if (m==&port && !gsp_native_find(entry)->calls) return 2;
                    if (m==&original) {
                        const bool transfer = !extend && time && !(mode&4) && (mode&8);
                        if ((rd_long(&c,target+eq::mproc::PWAKE)==sym("slide_offscr")) != transfer) return 2;
                        transfers += transfer;
                        extensions += extend && gsp_rd(&c,wrestler+eq::plyr::GETUP_TIME,16)!=time;
                    }
                }
                if (!machine_comparison::same(original,port)) {
                    std::fprintf(stderr,"%s time %u mode %u ST %08x/%08x\n",name,time,mode,
                                 gsp_get_st(&original.cpu),gsp_get_st(&port.cpu)); return 1;
                }
                constexpr auto persistent = (1u << A8) | (1u << A9) | (1u << A10) | (1u << A11) |
                                            (1u << A12) | (1u << A13) | (1u << SP);
                if (!extend && !machine_comparison::same(original,task,256,~persistent,0)) {
                    std::fprintf(stderr,"scheduled getup meter %s time %u mode %u\n",name,time,mode);
                    return 1;
                }
                ++cases;
            }
    }
    std::printf("%u getup controls matched with %u scheduler transfers and %u timer changes\n",cases,transfers,extensions);
    return transfers && extensions ? 0 : 2;
}
