#include "../machine_compare.h"
#include "xlat/eq.h"
#include <array>
#include <vector>

namespace wwf::game { bool register_life_warning(const SymbolLookup &, std::string &); }
namespace {
using namespace wwf;
using namespace game;
uint32_t resume;
using Diagnostic = std::array<uint32_t,2>;
std::vector<Diagnostic> *diagnostics;
int log_warning_error(gsp_t *c)
{
    diagnostics->push_back({c->r[A1],c->r[A2]});
    return 0;
}
int pause(gsp_t *c) { resume = gsp_pop(c); c->pc = kGspBack; return 1; }
int done(gsp_t *c) { resume = 0; c->pc = kGspBack; return 1; }
}

int check_warning()
{
    machine::Machine a,b;
    std::string error;
    if (!a.init("../../xlat",error) || !b.init("../../xlat",error)) return 2;
    unsigned starts = 0, phases = 0, writes = 0, allocation_errors = 0, deletion_errors = 0;
    namespace P = eq::plyr;
    for (unsigned player : {0u,1u,2u,3u}) for (unsigned mode = 0; mode < 5; ++mode)
        for (unsigned stop = 0; stop < 4; ++stop) {
            std::vector<int> ports[2];
            std::vector<Diagnostic> errors[2];
            for (auto *m : {&a,&b}) {
                if (!m->load_state("ladder.state")) return 2;
                auto sym = [&](const char *n){return m->symbol(n);};
                auto &c = m->cpu; game_ram_bytes = m->ram.data(); c.st_rest &= ~GSP_ST_IE;
                c.r[A12] = c.r[SP]-0x2000; c.r[A13] = sym("PRCSTR"); c.r[A10] = player;
                for (unsigned i=0; i<eq::game::NUM_WRES; ++i) {
                    const auto w = sym("SPRCSTR")+i*eq::mproc::SPRCSIZ;
                    wr_long(&c,sym("process_ptrs")+32*i, mode == 4 && i == 4 ? 0 : w);
                    wr_word(&c,w+P::PLYRNUM,i);
                    wr_word(&c,w+P::PLYR_SIDE,i == player || (mode == 3 && i == 4) ? (player&1) : 1-(player&1));
                    wr_word(&c,w+P::CLOSEST_NUM,i^1);
                    wr_word(&c,w+P::PLYRMODE,stop == 1 && i == (player^1) ? P::MODE_DEAD : 0);
                }
                const auto wrestler = sym("SPRCSTR")+player*eq::mproc::SPRCSIZ;
                wr_long(&c,c.r[A13]+eq::mproc::PDATA,wrestler);
                wr_word(&c,sym("temp_music"), stop & 1 ? 15 : 14);
                wr_word(&c,sym("royal_rumble"),mode == 1);
                wr_word(&c,sym("belt_type"),mode == 2);
                wr_long(&c,sym("CURRENT_LADDER"),sym("LADDER") + 32*(eq::progress_asm::FINAL_BATTLE-1));
                if (mode == 4 && stop == 2) wr_long(&c,sym("OFREE"),0);
                m->user = &ports[m == &b];
                m->sound_byte = [](void *u,int v){static_cast<std::vector<int> *>(u)->push_back(v);};
            }
            auto entry = a.symbol("flash_obj");
            unsigned phase = 0;
            while (entry && phase < 45) {
                uint32_t expected = 0;
                for (auto *m : {&a,&b}) {
                    auto sym = [&](const char *n){return m->symbol(n);};
                    gsp_native_clear(); game_ram_bytes = m->ram.data();
                    diagnostics = &errors[m == &b];
                    if (!gsp_native_register(sym("ERRORLOG"),1,log_warning_error,"warning diagnostic") || (m == &b && !register_life_warning(sym,error)) ||
                        !gsp_native_register(sym("PRCSLP"),1,pause,"sleep") || !gsp_native_register(sym("SUCIDE"),1,done,"die")) return 2;
                    if (phase == 3 && stop >= 2) {
                        if (mode == 4 && stop == 3) wr_long(&m->cpu,sym("OBJLST"),0); // Sprite removed by another process.
                        const unsigned number = stop == 2 ? player : player^1;
                        wr_word(&m->cpu,sym("SPRCSTR")+number*eq::mproc::SPRCSIZ+P::PLYRMODE,P::MODE_DEAD);
                    }
                    if (!gsp_run_until(&m->cpu,entry,kGspBack)) return m == &a ? 2 : 1;
                    if (m == &a) expected = resume;
                    else if (resume != expected || !gsp_native_find(entry) || !gsp_native_find(entry)->calls) return 1;
                }
                if (!machine_comparison::same(a,b) || a.cmos != b.cmos || ports[0] != ports[1] || errors[0] != errors[1]) {
                    std::fprintf(stderr,"danger player %u mode %u stop %u phase %u ST %08x/%08x CMOS %d ports %zu/%zu\n",
                                 player,mode,stop,phase,gsp_get_st(&a.cpu),gsp_get_st(&b.cpu),a.cmos==b.cmos,ports[0].size(),ports[1].size());
                    return 1;
                }
                entry=expected; ++phase;
            }
            if (entry) return 2;
            for (auto diagnostic : errors[0]) {
                if (diagnostic == Diagnostic{a.symbol("LIFEBAR::__blk365#p1.after_beginobj"),3}) ++allocation_errors;
                if (diagnostic == Diagnostic{a.symbol("LIFEBAR::__blk365#deldie.after_delobja8"),1}) ++deletion_errors;
            }
            ++starts; phases += phase; writes += unsigned(ports[0].size());
        }
    std::printf("%u low-health warnings matched over %u process boundaries and %u sound writes\n",starts,phases,writes);
    std::printf("%u allocation and %u deletion diagnostics matched caller and error number\n",allocation_errors,deletion_errors);
    return writes && allocation_errors && deletion_errors ? 0 : 2;
}
