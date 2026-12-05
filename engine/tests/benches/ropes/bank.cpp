#include "../machine_compare.h"
#include "game/rope_task.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace R=eq::ropes_asm;
using Log=std::vector<std::array<uint32_t,2>>;
Log *recorded;
uint32_t boundary;
int diagnostic(gsp_t *c) { recorded->push_back({c->r[A1],c->r[A2]}); return 0; }
int sleeping(gsp_t *c) { boundary=gsp_pop(c); c->pc=kGspBack; return 1; }
int exited(gsp_t *c) { boundary=0; c->pc=kGspBack; return 1; }
}

int check_bank()
{
    machine::Machine a,b,direct;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error) || !direct.init("../../xlat",error) ||
        !a.load_state("ladder.state") || !b.load_state("ladder.state") || !direct.load_state("ladder.state")) return 2;
    const auto initial=a.ram;
    unsigned cases=0,direct_cases=0,sprites=0,accepted=0,exits=0,errors=0;
    for (unsigned stage=0;stage<4;++stage) for (unsigned bank=0;bank<4;++bank)
        for (unsigned mode=0;mode<48;++mode) {
            Log logs[2]; uint32_t wake=0;
            const bool default_update = stage != 3 || !(mode & 16);
            for (auto *m : {&a,&b,&direct}) {
                if (m==&direct && !default_update) continue;
                m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *s){return m->symbol(s);};
                gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
                for (unsigned i=0;i<32;++i) c.r[i]=0x82640300+i;
                const auto parent=rd_long(&c,sym("ACTIVE")), data=parent+R::PDBLKSTART;
                const auto order=sym("SPRCSTR"), script=order+512, sequence=order+1024;
                wr_long(&c,parent+eq::mproc::PDATA,order);
                wr_word(&c,script,1+bank); wr_long(&c,script+16,sequence);
                for (unsigned i=0;i<4;++i) {
                    auto track=data+i*R::PDBLKSIZ;
                    const auto obj=sym("OBJSTR")+(8+2*i)*eq::display::OBSIZ;
                    wr_long(&c,track,i==3 && mode&4 ? 0 : obj);
                    wr_long(&c,track+R::PD_OBJ2,obj+eq::display::OBSIZ);
                    wr_word(&c,obj+eq::display::OID,1u<<eq::game::SUBHORZ_BIT);
                    wr_long(&c,track+R::PD_SCPTR,order+1536);
                    wr_word(&c,track+R::PD_SCCNT,3);
                    wr_long(&c,track+R::PD_SQPTR,sequence);
                    wr_word(&c,track+R::PD_SQCNT,mode%3);
                    wr_word(&c,sequence,8); wr_long(&c,sequence+16,sym("SUPER_9"));
                    const int priority=int((mode+i)%5)-2;
                    wr_word(&c,track+R::PD_PRIORITY,priority);
                    wr_word(&c,order+i*48,int(i%3)-1); wr_long(&c,order+i*48+16,script);
                }
                c.r[A13]=parent; c.r[SP]=eq::sys::STCKST; c.r[A12]=parent+eq::mproc::PRCSIZ-128;
                c.r[A11]=stage==0 ? bank : sym("__blk1#master_table")+bank*32;
                c.r[A9]=mode&16 ? sym("__blk64#done") : sym("rope_update");
                wr_word(&c,sym("reduce_bog"),mode&2);
                if (mode&8) wr_long(&c,sym("OFREE"),0);
                recorded=&logs[m==&b];
                if ((m==&b && !register_rope_process(sym,error)) ||
                    !gsp_native_register(sym("PRCSLP"),1,sleeping,"rope sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,exited,"rope death") ||
                    !gsp_native_register(sym("ERRORLOG"),1,diagnostic,"rope bank error")) {
                    std::fprintf(stderr,"%s\n",error.c_str()); return 2;
                }
                const char *entries[]={"rope","ROPES::__blk1.create_done.wake","new_command_wake","ROPES::__blk1.main_loop.wake"};
                const auto entry=sym(entries[stage]);
                boundary=~0u;
                bool ok;
                if (m==&direct) {
                    const Symbols symbols{sym,error};
                    bind_rope_task(symbols);
                    constexpr RopeWake phases[] = {RopeWake::create,RopeWake::created,RopeWake::order,RopeWake::tick};
                    ok = error.empty() && run_rope_task(&c,phases[stage]) &&
                         gsp_run_until(&c,c.pc,kGspBack);
                } else {
                    ok = gsp_run_until(&c,entry,kGspBack) != 0;
                }
                if (!ok) {
                    std::fprintf(stderr,"rope bank fault %08x stage %u bank %u mode %u\n",c.fault_pc,stage,bank,mode);
                    return m==&a ? 2 : 1;
                }
                if (m==&b && !gsp_native_find(entry)->calls) return 2;
                if (m==&a) {
                    if (boundary==~0u || (stage==0 && (boundary!=sym(entries[1]) || c.r[A0]!=2))) return 2;
                    wake=boundary; exits+=!wake;
                    for (unsigned i=0;i<4;++i) {
                        const auto track=data+i*R::PDBLKSIZ;
                        sprites+=stage==0 && !(mode&8) && rd_long(&c,track+R::PD_OBJ2)!=0;
                        accepted+=stage==2 && rd_long(&c,track+R::PD_SCPTR)==script;
                    }
                } else if (boundary!=wake) return 1;
            }
            if (!machine_comparison::same(a,b) || logs[0]!=logs[1]) {
                std::fprintf(stderr,"rope bank stage %u bank %u mode %u flags %08x/%08x errors %zu/%zu\n",
                             stage,bank,mode,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),logs[0].size(),logs[1].size()); return 1;
            }
            if (default_update) {
                constexpr uint32_t saved = (1u << A8) | (1u << A9) | (1u << A10) | (1u << A11) | (1u << SP);
                if (!machine_comparison::same(a,direct,256,~saved,0)) {
                    std::fprintf(stderr,"direct rope bank stage %u bank %u mode %u\n",stage,bank,mode); return 1;
                }
                ++direct_cases;
            }
            ++cases; errors+=unsigned(logs[0].size());
        }
    std::printf("%u rope bank boundaries and %u direct wakes matched, %u sprite pairs, %u accepted scripts, %u deaths and %u diagnostics\n",
                cases,direct_cases,sprites,accepted,exits,errors);
    return sprites && accepted && exits && errors ? 0 : 2;
}
