#include "../machine_compare.h"
#include "../cmos_fixture.h"
#include "game/lifebar.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Diagnostic = std::array<uint32_t,2>;
std::vector<Diagnostic> *errors;
int observe(gsp_t *c) { errors->push_back({c->r[A1],c->r[A2]}); return 0; }
}

int check_display()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state")) return 2;
    const auto baseline = a.ram;
    namespace G = eq::game;
    namespace L = eq::lifebar_asm;
    unsigned cases = 0, diagnostics = 0, meters = 0;
    for (auto name : {"start_credbox","update_credit_msg"})
        for (unsigned state : {G::INSELECT,G::INPARTY,G::INPREGAME,G::INPREGAME2,G::INGAME,0xffffu})
            for (unsigned mode = 0; mode < 32; ++mode) for (unsigned count : {0u,3u,10u,94u,255u}) {
                std::vector<Diagnostic> logs[2];
                for (auto *m : {&a,&b}) {
                    m->ram = baseline; game_ram_bytes = m->ram.data(); gsp_native_clear();
                    auto &c = m->cpu; auto sym = [&](const char *n){return m->symbol(n);};
                    gsp_set_st(&c, mode & 1 ? 0xf0000030 : 0x30);
                    for (unsigned i=0; i<32; ++i) c.r[i]=0x81396900+i;
                    c.r[SP]=eq::sys::STCKST; c.r[A13]=rd_long(&c,sym("ACTIVE"));
                    const auto other=rd_long(&c,c.r[A13]);
                    if (!other) return 2;
                    wr_long(&c,other,0);
                    wr_word(&c,other+eq::mproc::PROCID,mode&2 ? G::METER_PID : 0);
                    wr_word(&c,c.r[A13]+eq::mproc::PROCID,G::METER_PID);
                    for (auto offset : {L::P1CNTR,L::P2CNTR,L::P1STATE,L::P2STATE})
                        wr_word(&c,other+offset,0x1256);
                    wr_word(&c,sym("SHOW_CRD_FLAG"),mode&1); wr_word(&c,sym("GAMSTATE"),state);
                    cabinet_fixture::adjustment(&c,eq::audit::ADJFREPL,mode&4);
                    gsp_wr(&c,eq::link::CREDITS,8,count);
                    // The saved ladder already contains credit sprites that a redraw returns to OFREE.
                    if (mode&16) wr_long(&c,sym("OBJLST"),0);
                    if (mode&8) {
                        c.r[A0]=sym("__blk355#plate");
                        if (!call(&c,sym("BEGINOBJ_TBL"))) return 2;
                    }
                    if (mode&16) wr_long(&c,sym("OFREE"),0);
                    errors=&logs[m==&b];
                    if ((m==&b && !register_credit_panel(sym,error)) ||
                        !gsp_native_register(sym("ERRORLOG"),1,observe,"panel diagnostic")) return 2;
                    const auto entry=sym(name);
                    if (!call(&c,entry)) return m==&a ? 2 : 1;
                    if (m==&b && !gsp_native_find(entry)->calls) return 2;
                    if (m==&a) {
                        const bool reset = (mode & 2) && ((mode & 1) || state == G::INGAME);
                        if ((rd_word(&c,other+L::P1CNTR) == 1) != reset) return 2;
                        meters += reset;
                        if ((mode & 16) && !(mode & 8) && (state == G::INSELECT || (mode & 1))) {
                            const bool digits = !(mode & 4);
                            const auto label = sym("LIFEBAR::__blk355#freep.after_beginobj");
                            const auto units = sym("LIFEBAR::__blk355#cont.after_beginobj.1");
                            const auto tens = sym("LIFEBAR::__blk355#cont.after_beginobj.2");
                            const auto &log = logs[0];
                            if (log.empty() || log.back() != Diagnostic{label,3}) return 2;
                            if (digits && (log.size() < 3 || log[log.size()-3] != Diagnostic{units,3} ||
                                           log[log.size()-2] != Diagnostic{tens,3})) return 2;
                        }
                    }
                }
                if (!machine_comparison::same(a,b) || a.cmos!=b.cmos || logs[0]!=logs[1]) {
                    std::fprintf(stderr,"%s state %u mode %u credits %u ST %08x/%08x errors %zu/%zu\n",name,state,
                                 mode,count,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
                }
                diagnostics+=unsigned(logs[0].size()); ++cases;
            }
    std::printf("%u credit panels matched with %u meter resets and %u allocation diagnostics\n",cases,meters,diagnostics);
    return meters && diagnostics ? 0 : 2;
}
