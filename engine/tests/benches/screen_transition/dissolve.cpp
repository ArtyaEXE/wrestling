#include "../machine_compare.h"
#include "../screen_process.h"

namespace wwf::game {
bool register_screen_transition(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
struct Read { uint32_t addr; int bits; };
uint32_t next_pc;
int pause_child(gsp_t *c) { next_pc = gsp_pop(c); c->pc = kGspBack; return 1; }
int exit_child(gsp_t *c) { next_pc = 0; c->pc = kGspBack; return 1; }
}

int check_dissolve()
{
    using screen_bench::Process;
    namespace P = eq::mproc;
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (auto name : {"COPY_ARRAY","INIT_ARRAY","INIT_TABLES","PAL_RAM_OFF","DISPLAY_ARRAY"})
        for (auto delta : {0u, 0x10u, 0xff0u}) for (bool enabled : {false,true}) {
            std::vector<Read> reads[2];
            std::vector<std::array<uint32_t, 6>> batches[2];
            for (auto *m : {&a,&b}) {
                if (!m->load_state("ladder.state")) return 2;
                auto &c = m->cpu;
                gsp_native_clear();
                game_ram_bytes = m->ram.data();
                auto sym = [&](const char *n){ return m->symbol(n); };
                if (m == &b && !register_screen_transition(sym,error)) return 2;
                gsp_set_st(&c, 0x30 | (enabled ? GSP_ST_IE : 0));
                c.c = 1;
                c.r[A1] = c.r[A8] = sym("ARRAYS");
                c.r[A4] = 16+delta;
                c.r[A5] = 0x1f60;
                c.r[A9] = delta;
                c.r[A10] = 0x100000;
                for (unsigned i=0; i<1280; ++i) wr_long(&c,c.r[A8]+32*i,((i*61)%128)*0x2000 + 16*(i%10));
                for (unsigned i=0; i<m->fb.size(); ++i) m->fb[i]=uint16_t((i*7499u)^(i>>6)^delta);
                auto &sample = reads[m == &b];
                m->user=&sample;
                m->vram_read=[](void *user,uint32_t,uint32_t addr,int bits) {
                    static_cast<std::vector<Read> *>(user)->push_back({addr,bits});
                };
                if (std::string(name) == "DISPLAY_ARRAY") {
                    if (!gsp_native_register(sym("PRCSLP"), 1, pause_child, "pause child") ||
                        !gsp_native_register(sym("SUCIDE"), 1, exit_child, "child done")) return 2;
                    c.r[A12] = c.r[SP] - 0x400;
                    next_pc = sym(name);
                    auto &trace = batches[m == &b];
                    while (next_pc && trace.size() < 7) {
                        if (!gsp_run_until(&c,next_pc,kGspBack)) return m == &a ? 2 : 1;
                        trace.push_back({next_pc,c.r[A0],c.r[A8],c.r[A10],c.r[A12],gsp_get_st(&c)});
                    }
                    if (next_pc || trace.size() != 6) return m == &a ? 2 : 1;
                } else if (!call(&c,sym(name))) return m == &a ? 2 : 1;
                if (m == &b && (!gsp_native_find(sym(name)) || !gsp_native_find(sym(name))->calls)) return 2;
            }
            if (batches[0] != batches[1] || !machine_comparison::same(a,b) || a.fb != b.fb || a.sysctrl!=b.sysctrl ||
                !std::equal(a.dma,a.dma+16,b.dma) || reads[0].size()!=reads[1].size() ||
                !std::equal(reads[0].begin(),reads[0].end(),reads[1].begin(),[](Read x,Read y) {
                    return x.addr==y.addr && x.bits==y.bits;
                })) {
                std::fprintf(stderr,"%s offset %u IE %d ST %08x/%08x\n",name,delta,enabled,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu));
                return 1;
            }
        }
    for (unsigned seed : {0u,0x43562108u,~0u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("BLOW_0_TO_1")) return 2;
            run.core.poke32(run.sym("RAND"),seed);
            auto first=run.sym("SCREEN::BLOW_0_TO_1.wake1"), child=run.sym("DISPLAY_ARRAY");
            bool began=false, finished=false;
            std::vector<Process::Tick> frames;
            for (unsigned i=0; i<110; ++i) {
                if (!run.step({},frames)) return 1;
                if (cpp && (i>=expected.size() || frames.back()!=expected[i])) {
                    std::fprintf(stderr,"pixel dissolve seed %08x frame %u wake %08x\n",seed,i+1,unsigned(frames.back()[1]));
                    return 1;
                }
                began |= run.core.peek32(run.parent+P::PWAKE)==first;
                uint32_t current=run.core.peek32(run.sym("ACTIVE"));
                while (current && current!=run.parent) current=run.core.peek32(current);
                if (!current) { finished=true; break; }
            }
            if (!began || !finished) return 2;
            if (!cpp) expected=std::move(frames);
            else {
                const auto entry=gsp_native_find(child);
                if (frames.size()!=expected.size() || !entry || entry->calls!=20) return 1;
            }
        }
    }
    return 0;
}
