#include "../machine_compare.h"
#include "../cmos_fixture.h"
#include "game/lifebar.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace L = eq::lifebar_asm;
namespace P = eq::mproc;
using Log = std::vector<std::array<uint32_t,2>>;
Log *diagnostics;
int observe_error(gsp_t *c) { diagnostics->push_back({c->r[A1],c->r[A2]}); return 0; }
int sleeping(gsp_t *c) { c->pc = kGspBack; return 1; }
}

int check_ticks()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline = a.ram;
    const auto cmos = a.cmos;
    unsigned cases = 0, repeated = 0, children = 0, errors = 0;
    for (bool start : {true,false}) for (unsigned mode = 0; mode < 64; ++mode) {
        for (unsigned phase = 0; phase < 8; ++phase) {
            Log logs[2];
            for (auto *m : {&a,&b}) {
                m->ram = baseline; m->cmos = cmos; game_ram_bytes = m->ram.data(); gsp_native_clear();
                auto sym = [&](const char *n){ return m->symbol(n); };
                auto &c = m->cpu;
                gsp_set_st(&c,mode & 1 ? 0xf0000030 : 0x30);
                for (unsigned i=0; i<32; ++i) c.r[i]=0x81684100+i;
                c.r[SP]=eq::sys::STCKST;
                c.r[A13]=rd_long(&c,sym("ACTIVE")); c.r[A12]=c.r[A13]+P::PRCSIZ-32;
                c.r[A8]=phase&1 ? 2 : 0; c.r[A9]=phase&1 ? 3 : 1;
                const auto roster=sym("process_ptrs"), wrestlers=sym("SPRCSTR");
                for (unsigned i=0; i<eq::game::NUM_WRES; ++i) {
                    const auto proc=wrestlers+i*P::SPRCSIZ, life=sym("life_data")+i*L::PLT_SIZE;
                    wr_long(&c,roster+32*i,proc);
                    wr_word(&c,proc+eq::plyr::WRESTLERNUM,i);
                    wr_word(&c,proc+eq::plyr::PLYRNUM,i);
                    wr_word(&c,proc+eq::plyr::OUTSIDE_ALONE,(mode+i)&1);
                    wr_word(&c,life+L::PLT_LIFE,15+i);
                    wr_word(&c,life+L::PLT_CLIFE,22-i);
                    wr_word(&c,life+L::PLT_COMBO_SIZE,5);
                }
                const unsigned players = mode & 3;
                wr_word(&c,sym("PSTATUS"),players);
                wr_long(&c,sym("WHICH_SCREEN"),mode&4 ? sym("DUMRETS") : 0);
                wr_word(&c,sym("NUM_OPPS"),mode&8 ? 1 : 3);
                wr_word(&c,sym("royal_rumble"),0);
                wr_word(&c,sym("p1winstreak"),phase&1 ? 12 : 0);
                wr_word(&c,sym("p2winstreak"),phase&2 ? 8 : 0);
                wr_word(&c,sym("SHOW_CRD_FLAG"),0); wr_word(&c,sym("GAMSTATE"),eq::game::INGAME);
                cabinet_fixture::adjustment(&c,eq::audit::ADJFREPL,mode&16 ? 1 : 0);
                cabinet_fixture::adjustment(&c,eq::audit::ADJCSTRT,3);
                gsp_wr(&c,eq::link::CREDITS,8,0);
                for (unsigned side=0; side<2; ++side) {
                    const auto meter=sym("meter_data")+side*L::MD_SIZE;
                    wr_word(&c,meter+L::MD_LINK,side);
                    const auto obj=sym("OBJSTR")+(8+side*4)*eq::display::OBSIZ;
                    wr_long(&c,meter+L::MD_NAME,obj);
                    wr_long(&c,meter+L::MD_LIFE,obj+eq::display::OBSIZ);
                    wr_word(&c,c.r[A13]+(side ? L::P2STATE : L::P1STATE),side ? phase&1 : (phase>>1)&1);
                    wr_word(&c,c.r[A13]+(side ? L::P2CNTR : L::P1CNTR),phase&4 ? 2 : 1);
                }
                const auto first_free=rd_long(&c,sym("FREE"));
                if (mode&32) wr_long(&c,sym("FREE"),0);
                diagnostics=&logs[m==&b];
                if ((m==&b && !register_meter_process(sym,error)) ||
                    !gsp_native_register(sym("ERRORLOG"),1,observe_error,"meter diagnostic") ||
                    !gsp_native_register(sym("PRCSLP"),1,sleeping,"meter sleep")) {
                    std::fprintf(stderr,"%s\n",error.c_str()); return 2;
                }
                const auto wake=sym("LIFEBAR::__blk211.ok.wake"), entry=start ? sym("meters") : wake;
                if (!gsp_run_until(&c,entry,kGspBack)) return m==&a ? 2 : 1;
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) {
                    if (!gsp_native_find(sym("PRCSLP"))->calls || c.r[A0]!=1 || rd_long(&c,c.r[SP])!=wake) return 2;
                    if (start && !(mode&32)) {
                        if (rd_long(&c,c.r[A13])!=first_free || rd_long(&c,first_free+P::PWAKE)!=sym("announce_match")) return 2;
                        ++children;
                    }
                    if (rd_word(&c,c.r[A13]+L::P2CNTR)==0xffffffffu) ++repeated;
                }
            }
            if (!machine_comparison::same(a,b) || a.cmos!=b.cmos || logs[0]!=logs[1]) {
                std::fprintf(stderr,"meters start %u mode %u phase %u ST %08x/%08x errors %zu/%zu\n",start,mode,phase,
                             gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
            }
            ++cases; errors+=unsigned(logs[0].size());
        }
    }
    std::printf("%u meter process ticks matched, %u announcers, %u repeated P2 countdowns, %u diagnostics\n",
                cases,children,repeated,errors);
    return children && repeated && errors ? 0 : 2;
}
