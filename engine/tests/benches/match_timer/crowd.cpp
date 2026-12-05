#include "../process_pool.h"
#include "../machine_compare.h"
#include "game/match_clock.h"
#include "machine/machine.h"
#include <cstdio>

namespace {
int pause_tick(gsp_t *c)
{
    using namespace wwf::game;
    c->r[A7] = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}
}
int check_crowd()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace M=eq::mproc;
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    const auto blank=a.ram;
    unsigned wakes=0, holds=0, announced=0, cases=0;
    for (bool final : {false,true}) for (bool rumble : {false,true})
        for (unsigned live_side : {0u,1u}) for (unsigned status : {1u,2u,3u})
        for (unsigned remaining : {0u,1u}) for (unsigned tick : {0u,1u}) {
            for (auto *m : {&a,&b,&direct}) {
                m->ram=blank;
                gsp_native_clear();
                game_ram_bytes=m->ram.data();
                auto sym=[&](const char *n){return m->symbol(n);};
                auto &c=m->cpu;
                for (unsigned i=0;i<32;++i) c.r[i]=0;
                c.r[SP]=eq::sys::STCKST;
                gsp_set_st(&c,0x30);
                process_bench::reset(&c,sym("PRCSTR"),sym("FREE"),sym("ACTIVE"));
                const auto w=sym("SPRCSTR"), timer=w+2*M::SPRCSIZ, crowd=w+3*M::SPRCSIZ;
                c.r[A13]=timer;
                c.r[A12]=timer+M::SPRCSIZ-256;
                wr_long(&c,sym("ACTIVE"),timer);
                wr_long(&c,sym("process_ptrs"),w);
                wr_word(&c,w+P::PLYR_SIDE,live_side);
                wr_word(&c,w+P::PLYRMODE,P::MODE_NORMAL);
                wr_word(&c,sym("PSTATUS"),status);
                wr_word(&c,sym("royal_rumble"),rumble);
                wr_word(&c,sym("belt_type"),1);
                wr_long(&c,sym("CURRENT_LADDER"),sym("LADDER")+(eq::progress_asm::FINAL_BATTLE-(final?1:2))*32);
                wr_word(&c,sym("wrestler_count"),remaining);
                wr_word(&c,sym("reduce_bog"),4);
                wr_long(&c,sym("crowd_process"),crowd);
                wr_word(&c,crowd+M::PTIME,89);
                wr_long(&c,sym("match_time"),0x010002);
                wr_word(&c,sym("PCNT"),100);
                wr_word(&c,sym("__blk446#last_dead"),tick ? 99 : 90);
                wr_word(&c,sym("__blk446#pin_timeout"),1);
                const auto entry=sym("WRESTLE2::__blk446.loop.wake");
                if (m==&direct) {
                    const auto next=advance_match_clock(&c,MatchClockWake::tick,timer,{});
                    if (!next || next->wake!=entry || next->ticks!=1 || next->locals.a9!=a.cpu.r[A9]) return 1;
                    continue;
                }
                if ((m==&b && !register_match_timer(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,pause_tick,"end clock tick")) return 2;
                if (!gsp_run_until(&c,entry,kGspBack)) return m==&a ? 2 : 1;
                if (c.r[A7]!=entry || (m==&b && !gsp_native_find(entry)->calls)) return 1;
                const bool woke=rd_word(&c,crowd+M::PTIME)==1;
                const bool drones=rumble ? live_side==0 : final && (status & (1u<<live_side));
                const bool expected=!tick && !(drones && remaining);
                const auto child=rd_long(&c,timer);
                if (woke!=expected || rd_word(&c,sym("reduce_bog"))!=(expected ? 0u : 4u) ||
                    !child || rd_long(&c,child+M::PWAKE)!=sym(tick ? "announce_rnd_winner" : "pin_prompt")) {
                    std::fprintf(stderr,"timer final %d rumble %d side %u status %u remaining %u tick %u, wake %d child %08x\n",
                                 final,rumble,live_side,status,remaining,tick,woke,child);
                    return m==&a ? 2 : 1;
                }
                if (m==&a) { wakes+=woke; holds+=!woke && !tick; announced+=tick; }
            }
            if (!machine_comparison::same(a,b,256,UINT32_MAX,0) ||
                !machine_comparison::same(a,direct,256,UINT32_MAX,0)) return 1;
            ++cases;
        }
    std::printf("%u clock ticks, %u crowd wakes, %u deferred, %u rounds announced without a pin\n",cases,wakes,holds,announced);
    return wakes && holds && announced ? 0 : 2;
}
