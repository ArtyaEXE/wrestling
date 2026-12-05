#include "../machine_compare.h"
#include "game/screen_shake.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }
namespace {
using namespace wwf;
using namespace game;
using Error=std::array<uint32_t,2>;
std::vector<Error> *errors;
int observe(gsp_t *c) { errors->push_back({c->r[A1],c->r[A2]}); return 0; }
uint32_t next;
int pause(gsp_t *c) { next=gsp_pop(c); c->pc=kGspBack; return 1; }
int done(gsp_t *c) { next=0; c->pc=kGspBack; return 1; }
}

int check_shake()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error)) return 2;
    unsigned cases=0, diagnostics=0, boundaries=0, direct_requests=0, unavailable=0;
    for (uint32_t ticks : {0u,0xffffu,1u,9u,25u,0x7fffu}) for (unsigned mode=0; mode<32; ++mode) {
        std::vector<Error> logs[2];
        for (auto *m : {&a,&b,&direct}) {
            if (m==&direct && (mode&16)) continue;
            if (!m->load_state("ladder.state")) return 2;
            auto &c=m->cpu; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto sym=[&](const char *n){return m->symbol(n);};
            gsp_set_st(&c,0x30u | (mode&1 ? 0xf0000000u : 0));
            const auto player=sym("SPRCSTR"), old=sym("PRCSTR"), spare=old+eq::mproc::PRCSIZ;
            c.r[SP]=eq::sys::STCKST; c.r[A13]=player; c.r[A12]=player+eq::mproc::SPRCSIZ-64;
            wr_long(&c,sym("ACTIVE"),player); wr_long(&c,player,old); wr_long(&c,old,0);
            wr_word(&c,old+eq::mproc::PROCID,eq::game::SHAKE_PID|(mode&4 ? 0x8000u : 0));
            wr_long(&c,sym("FREE"),mode&8 ? 0 : spare); wr_long(&c,spare,0);
            wr_word(&c,sym("__blk111#SHK_ON"),mode&2 ? 1 : 0);
            wr_long(&c,sym("__blk111#Y_ADJ"),mode&1 ? 0x4567ffff : 0xfefe0011);
            wr_long(&c,sym("WORLDTLY"),mode&1 ? 0xfffffff0u : 0x12340020u);
            c.r[A10]=gsp_sext(ticks,16);
            if (m==&direct) {
                if (!register_screen_shake(sym,error)) return 2;
                const auto initial = c;
                const auto ram = m->ram;
                const bool expected = !(mode&8) || static_cast<int32_t>(c.r[A10]) <= 0;
                if (try_start_screen_shake(&c, player, c.r[A10], {c.r[A8], c.r[A9], c.r[A10], c.r[A11]}) != expected ||
                    !std::equal(std::begin(c.r), std::end(c.r), std::begin(initial.r)) || gsp_get_st(&c)!=gsp_get_st(&initial) ||
                    (!expected && m->ram!=ram) || (expected && !machine_comparison::same(a,direct,256,UINT32_MAX,0))) {
                    std::fprintf(stderr,"direct shake request %x mode %x\n",ticks,mode);
                    return 1;
                }
                if (expected) ++direct_requests;
                else ++unavailable;
                continue;
            }
            auto entry=sym("SHAKER2");
            if (mode&16) {
                const auto script=sym("ram_lst");
                wr_word(&c,script,0x801f); wr_word(&c,script+16,ticks); wr_word(&c,script+32,0x8049);
                c.r[A0]=script; entry=sym("change_anim1a");
            }
            errors=&logs[m==&b];
            if ((m==&b && (!register_screen_shake(sym,error) || !register_anim(sym,error))) ||
                !gsp_native_register(sym("ERRORLOG"),1,observe,"shake diagnostic")) return 2;
            if (!call(&c,entry)) return m==&a ? 2 : 1;
            if (m==&b && !gsp_native_find(entry)->calls) return 2;
        }
        if (!machine_comparison::same(a,b) || logs[0]!=logs[1] || a.cmos!=b.cmos) {
            std::fprintf(stderr,"shake ticks %x mode %x ST %08x/%08x errors %zu/%zu\n",ticks,mode,
                         gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
        }
        diagnostics+=unsigned(logs[0].size()); ++cases;
    }
    for (unsigned ticks : {1u,2u,8u,9u,10u,22u,64u}) for (unsigned variant=0; variant<4; ++variant) {
        for (auto *m : {&a,&b,&direct}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes=m->ram.data(); auto &c=m->cpu;
            gsp_set_st(&c,0x30); c.r[A10]=ticks;
            wr_long(&c,m->symbol("WORLDTLY"),variant&1 ? 0x80000004u : 0xfffffff0u);
            wr_word(&c,m->symbol("__blk111#SHK_ON"),1);
        }
        auto entry=a.symbol("__blk111#shaker");
        for (unsigned tick=0; tick<=ticks; ++tick) {
            uint32_t expected=0;
            for (auto *m : {&a,&b,&direct}) {
                game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                if (variant&2 && tick==1) wr_long(&c,sym("WORLDTLY"),rd_long(&c,sym("WORLDTLY"))+0x18441);
                if (m==&direct) {
                    const auto next_state = tick_screen_shake(&c,tick==0,current_process_locals(&c));
                    if (next_state.has_value() != bool(expected)) return 1;
                    if (next_state) {
                        if (next_state->a9 != a.cpu.r[A9] || next_state->a10 != a.cpu.r[A10] ||
                            next_state->a11 != a.cpu.r[A11]) return 1;
                        publish_process_locals(&c,*next_state);
                    }
                    continue;
                }
                if ((m==&b && !register_screen_shake(sym,error)) || !gsp_native_register(sym("PRCSLP"),1,pause,"shake sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,done,"shake removal")) return 2;
                if (!gsp_run_until(&c,entry,kGspBack)) return m==&a ? 2 : 1;
                if (m==&a) expected=next;
                else if (next!=expected || !gsp_native_find(entry)->calls) return 1;
            }
            if (!machine_comparison::same(a,b) || !machine_comparison::same(a,direct,256,UINT32_MAX,0)) {
                std::fprintf(stderr,"shake duration %u variant %u wake %u\n",ticks,variant,tick); return 1;
            }
            if (expected!=(tick==ticks ? 0 : a.symbol("UTIL::__blk111.table_ok.wake"))) return 2;
            entry=expected; ++boundaries;
        }
    }
    std::printf("%u shake requests and %u process boundaries matched with %u errors\n",cases,boundaries,diagnostics);
    std::printf("%u direct shake requests matched; %u full-pool requests left state intact for the diagnostic path\n",
                direct_requests,unavailable);
    return diagnostics ? 0 : 2;
}
