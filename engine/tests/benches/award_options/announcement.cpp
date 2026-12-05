#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace wwf::game {
bool register_match_title(const SymbolLookup &, std::string &);
bool register_attract_scenes(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
int pause(gsp_t *c) { resume=gsp_pop(c); c->pc=kGspBack; return 1; }
int done(gsp_t *c) { resume=0; c->pc=kGspBack; return 1; }
using Diagnostic=std::array<uint32_t,2>;
std::vector<Diagnostic> *errors;
int observe(gsp_t *c) { errors->push_back({c->r[A1],c->r[A2]}); return 0; }
}

int check_announcement()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned cases=0, steps=0, failures=0, commands=0;
    for (unsigned number : {0u,1u,9u,10u,99u,100u,101u,109u,110u,345u,999u,1000u,0xffffu}) {
      for (unsigned mode=0; mode<6; ++mode) {
        const bool press = mode%2;
        const bool final = mode==2 || mode==3;
        std::vector<Diagnostic> logs[2];
        std::vector<int> ports[2];
        for (auto *m : {&a,&b}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes=m->ram.data(); auto &c=m->cpu; c.st_rest &= ~GSP_ST_IE;
            auto sym=[&](const char *name){return m->symbol(name);};
            c.r[A13]=rd_long(&c,sym("ACTIVE")); c.r[A12]=c.r[SP]-0x3000;
            wr_word(&c,sym("PSTATUS"),mode==0 ? 0 : 1);
            wr_word(&c,sym("match_cnt"),number);
            wr_word(&c,sym("HALT"),1);
            wr_word(&c,sym("belt_type"),mode==3);
            wr_long(&c,sym("CURRENT_LADDER"),sym("LADDER")+(final ? (eq::progress_asm::FINAL_BATTLE-1)*32 : 0));
            for (unsigned i=0; i<39; ++i) wr_long(&c,sym("ram_lst")+32*i,0x12345678+i);
            if (mode==4) wr_long(&c,sym("OFREE"),0);
            if (mode==5) wr_long(&c,sym("FREE"),0);
            const auto other=rd_long(&c,c.r[A13]);
            if (!other) return 2;
            wr_word(&c,other+eq::mproc::PROCID,eq::game::PU_CHECK_PID);
            m->user=&ports[m==&b];
            m->sound_byte=[](void *u,int v){static_cast<std::vector<int> *>(u)->push_back(v);};
        }
        auto entry=a.symbol("announce_match");
        unsigned tick=0;
        while (entry && tick<140) {
            uint32_t expected=0;
            for (auto *m : {&a,&b}) {
                gsp_native_clear(); game_ram_bytes=m->ram.data();
                auto &c=m->cpu;
                auto sym=[&](const char *n){return m->symbol(n);};
                errors=&logs[m==&b];
                if ((m==&b && (!register_match_title(sym,error) || !register_attract_scenes(sym,error))) ||
                    !gsp_native_register(sym("PRCSLP"),1,pause,"sleep") || !gsp_native_register(sym("SUCIDE"),1,done,"die") ||
                    !gsp_native_register(sym("ERRORLOG"),1,observe,"announcement diagnostic")) return 2;
                for (unsigned i=0; i<4; ++i) wr_word(&c,sym("switches_cur")+16*i,0);
                if (press && tick==36) wr_word(&c,sym("switches_cur")+rd_word(&c,sym("but_offs")),1);
                if (!gsp_run_until(&c,entry,kGspBack)) return m==&a ? 2 : 1;
                if (m==&a) expected=resume;
                else if (resume!=expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a,b) || a.cmos!=b.cmos || logs[0]!=logs[1] || ports[0]!=ports[1]) {
                std::fprintf(stderr,"match %u mode %u press %d tick %u ST %08x/%08x diagnostics %zu/%zu sound %zu/%zu\n",
                             number,mode,press,tick,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size(),ports[0].size(),ports[1].size());
                return 1;
            }
            entry=expected; ++tick;
        }
        if (entry || tick!=(mode==0 ? 1u : press ? 59u : 135u)) return 2;
        failures+=unsigned(logs[0].size()); commands+=unsigned(ports[0].size()); steps+=tick; ++cases;
      }
    }
    std::printf("%u match introductions matched over %u steps with %u diagnostics and %u sound writes\n",cases,steps,failures,commands);
    return failures && commands ? 0 : 2;
}
