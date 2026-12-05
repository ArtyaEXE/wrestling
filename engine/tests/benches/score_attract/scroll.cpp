#include "../machine_compare.h"
#include "game/high_scores.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_attract_scenes(const SymbolLookup &, std::string &);
bool register_screen_transition(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause_rows(gsp_t *c) { resume=gsp_pop(c); c->pc=kGspBack; return 1; }
}

int check_scroll()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    for (bool inter : {true,false}) {
        const auto limit = inter ? eq::hstd_asm::INTER_TAB_ENTRIES : eq::hstd_asm::BEATEN_TAB_ENTRIES;
        const char *entries[] = {
            inter ? "ATTRACT::show_hstd.wake2" : "ATTRACT::JUST_WAIT_I.wake2",
            inter ? "ATTRACT::WAIT_ON_THOSE_BUTS_I.wake1" : "ATTRACT::WAIT_ON_THOSE_BUTS.wake1",
            inter ? "ATTRACT::WAIT_ON_THOSE_BUTS_I.wake2" : "ATTRACT::WAIT_ON_THOSE_BUTS.wake2",
            inter ? "ATTRACT::DELAY_SCROLL_I.wake" : "ATTRACT::DELAY_SCROLL.wake",
            inter ? "ATTRACT::MORE_WAITING_I.wake" : "ATTRACT::MORE_WAITING.wake"
        };
        for (auto name : entries) for (auto starting : {1u,limit-6,limit-5,limit-1,limit,0xffffu})
            for (unsigned mode=0; mode<6; ++mode) {
                uint32_t expected=0;
                for (auto *m : {&a,&b}) {
                    if (!m->load_state("ladder.state")) return 2;
                    gsp_native_clear();
                    game_ram_bytes=m->ram.data();
                    auto &c=m->cpu;
                    c.st_rest &= ~GSP_ST_IE;
                    c.r[A8]=c.r[A10]=mode%2+1;
                    c.r[A11]=mode%3+1;
                    c.r[A9]=2;
                    c.r[A12]=c.r[SP]-0x1200;
                    auto sym=[&](const char *n){return m->symbol(n);};
                    wr_word(&c,sym("PSTATUS"),0);
                    wr_word(&c,sym("starting_num"),starting);
                    wr_word(&c,sym("not_blank"),mode==2);
                    for (unsigned i=0;i<4;++i) wr_word(&c,sym("switches_cur")+i*16,0);
                    if (mode>=4) wr_word(&c,sym("switches_cur")+rd_word(&c,sym("but_offs")+(mode-4)*16),1);
                    if (m==&b && (!register_high_scores(sym,error) || !register_score_attract(sym,error) ||
                                  !register_attract_scenes(sym,error) || !register_screen_transition(sym,error))) return 2;
                    if (!gsp_native_register(sym("PRCSLP"),1,pause_rows,"pause on next score-table sleep")) return 2;
                    resume=0;
                    if (!gsp_run_until(&c,sym(name),kGspBack)) return m==&a ? 2 : 1;
                    if (m==&a) expected=resume;
                    else if (resume!=expected || !resume || !gsp_native_find(sym(name)) || !gsp_native_find(sym(name))->calls) return 1;
                }
                if (!machine_comparison::same(a,b) || a.cmos!=b.cmos || a.fb!=b.fb) {
                    std::fprintf(stderr,"%s starting %u mode %u wake %08x ST %08x/%08x\n",
                                 name,starting,mode,expected,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                    return 1;
                }
            }
    }
    const char *parents[]{"ATTRACT::JUST_WAIT_I.after_wait_on_butn","ATTRACT::JUST_WAIT.after_wait_on_butn.1",
                          "ATTRACT::JUST_WAIT.after_wait_on_butn.2","ATTRACT::JUST_WAIT.after_wait_on_butn.3",
                          "ATTRACT::JUST_WAIT.after_wait_on_butn.4"};
    for (auto parent : parents) {
        uint32_t expected=0;
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            gsp_native_clear();
            game_ram_bytes=m->ram.data();
            auto sym=[&](const char *n){ return m->symbol(n); };
            auto &c=m->cpu;
            c.st_rest &= ~GSP_ST_IE;
            c.r[A12] = c.r[SP] - 0x1400;
            c.r[A10] = 1;
            wr_long(&c,c.r[A12],sym(parent));
            wr_long(&c,c.r[A12]+32,kGspBack);
            for (unsigned i=0;i<4;++i) wr_word(&c,sym("switches_cur")+i*16,0);
            if (m==&b && (!register_high_scores(sym,error) || !register_score_attract(sym,error) ||
                          !register_attract_scenes(sym,error) || !register_screen_transition(sym,error))) return 2;
            if (!gsp_native_register(sym("PRCSLP"),1,pause_rows,"pause on score page")) return 2;
            resume=0;
            if (!gsp_run_until(&c,sym("ATTRACT::__blk215.lp.wake"),kGspBack)) return m==&a ? 2 : 1;
            if (m==&a) expected=resume;
            else if (resume!=expected) return 1;
        }
        if (!machine_comparison::same(a,b) || a.fb!=b.fb || a.cmos!=b.cmos) {
            std::fprintf(stderr,"score page return %s wake %08x ST %08x/%08x\n",parent,expected,
                         gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
            return 1;
        }
    }
    return 0;
}
