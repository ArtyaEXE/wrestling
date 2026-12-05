#include "../machine_compare.h"
#include "game/award_icons.h"
#include "xlat/eq.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
}

int check_counters()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline=a.ram;
    unsigned cases=0, credited=0, wrapped=0;
    for (bool match : {false,true}) for (unsigned index=0;index<32;++index) {
        for (unsigned mode=0; mode<32; ++mode) {
            for (auto *m : {&a,&b}) {
                m->ram=baseline; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                uint32_t status=(mode&1 ? 0xf0000030u : 0x30u);
                if (mode&2) status|=16u<<6; // Field 1 narrows the two separate saves and restores.
                gsp_set_st(&c,status);
                for (unsigned reg=0;reg<32;++reg) c.r[reg]=0xfee68300+reg;
                c.r[SP]=eq::sys::STCKST; c.r[A0]=sym("SPRCSTR"); c.r[A10]=index;
                constexpr unsigned players[]={0,1,2,0xffff};
                const auto number=players[(mode>>2)&3];
                wr_word(&c,c.r[A0]+eq::plyr::PLYRNUM,number);
                const bool right=mode&16;
                wr_word(&c,c.r[A0]+eq::plyr::PLYR_SIDE,right ? 0x80 : 0x100);
                const auto counts=sym(match ? (right ? "p2mtch_award" : "p1mtch_award") :
                                                (right ? "p2rnd_award" : "p1rnd_award")) + index*8;
                const auto old=(mode&1 ? 255u : 127u);
                gsp_wr(&c,counts,8,old);
                const auto reward=gsp_rd(&c,sym("award_icons")+index*8,8);
                const auto entry=sym(match ? "match_award" : "round_award");
                if (m==&b) {
                    if (!register_award_icons(sym,error)) return 2;
                    std::array<uint32_t, 32> regs;
                    std::copy_n(c.r, regs.size(), regs.begin());
                    const auto original_status = gsp_get_st(&c);
                    const auto expected = number == 2 ? old : (old + reward) & 255;
                    grant_award(&c, c.r[A0], index, match ? AwardScope::match : AwardScope::round);
                    if (gsp_rd(&c, counts, 8) != expected || !std::equal(regs.begin(), regs.end(), c.r) ||
                        gsp_get_st(&c) != original_status)
                        return 1;
                    gsp_wr(&c, counts, 8, old);
                }
                if (!call(&c,entry)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) {
                    const auto expected=number==2 ? old : (old+reward)&255;
                    if (gsp_rd(&c,counts,8)!=expected) return 2;
                    credited+=expected!=old; wrapped+=expected<old;
                }
            }
            if (!machine_comparison::same(a,b)) {
                std::fprintf(stderr,"award match %u index %u mode %u flags %08x/%08x\n",match,index,mode,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu)); return 1;
            }
            ++cases;
        }
    }
    std::printf("%u round and match awards matched on both entries across 32 slots, %u updates, %u wrapped bytes\n",
                cases,credited,wrapped);
    return credited && wrapped ? 0 : 2;
}
