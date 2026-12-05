#include "../machine_compare.h"
#include <array>
#include <vector>
#include "game/match_roster.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace M = eq::mproc;
namespace D = eq::display;

using Errors = std::vector<std::array<uint32_t,2>>;
Errors *observed;
int log_error(gsp_t *c) { observed->push_back({c->r[A1], c->r[A2]}); return 0; }

int stop_process(gsp_t *c) { c->pc = kGspBack; return 1; }

struct Comparison {
    machine::Machine original, native;
    std::string error;
    unsigned cases = 0;

    template<class Setup>
    int run(const char *name, Setup setup, int counter = -1, unsigned expected_errors = 0)
    {
        Errors errors[2];
        for (auto *m : {&original, &native}) {
            if (!m->load_state("ladder.state")) return 2;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            auto &c = m->cpu;
            gsp_set_st(&c, cases & 1 ? 0xf0000030 : 0x30);
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x86542000 + i;
            c.r[SP] = eq::sys::STCKST;
            auto sym = [&](const char *n){ return m->symbol(n); };
            c.r[A13] = sym("SPRCSTR");
            c.r[A12] = c.r[A13] + M::SPRCSIZ - 32;
            setup(*m);
            if (m == &native && (!register_match_roster(sym,error) || !register_anim(sym,error))) {
                std::fprintf(stderr,"%s\n",error.c_str()); return 2;
            }
            observed = &errors[m == &native];
            if (!gsp_native_register(sym("ERRORLOG"),1,log_error,"match diagnostic")) return 2;
            auto pc = sym(name);
            if (counter < 0) {
                if (!call(&c,pc)) return m == &original ? 2 : 1;
            } else {
                const auto wake = sym("WRESTLE2::__blk459.wc_loop.wake");
                if (!gsp_native_register(sym("PRCSLP"),1,stop_process,"counter sleep") ||
                    !gsp_native_register(sym("SUCIDE"),1,stop_process,"counter exit")) return 2;
                if (!gsp_run_until(&c,pc,kGspBack) || rd_long(&c,c.r[SP]) != wake || c.r[A0] != 0x7fff) return 1;
                if (counter < 9) {
                    wr_word(&c,sym("wrestler_count"),counter);
                    pc = gsp_pop(&c);
                    if (!gsp_run_until(&c,pc,kGspBack)) return 1;
                    if (!counter && !gsp_native_find(sym("SUCIDE"))->calls) return 1;
                    if (counter && rd_long(&c,c.r[SP]) != wake) return 1;
                }
            }
            if (m == &native && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
        }
        if (!machine_comparison::same(original,native) || original.cmos != native.cmos ||
            errors[0] != errors[1] || errors[0].size() != expected_errors) {
            std::fprintf(stderr,"%s case %u flags %08x/%08x\n",name,cases,
                         gsp_get_st(&original.cpu),gsp_get_st(&native.cpu));
            for (unsigned side = 0; side < 2; ++side) {
                for (const auto &e : errors[side])
                    std::fprintf(stderr, "%s diagnostic %08x code %u\n",side ? "native" : "original",e[0],e[1]);
            }
            return 1;
        }
        ++cases;
        return 0;
    }
};
}

int check_roster()
{
    Comparison t;
    if (!t.original.init("../../xlat",t.error) || !t.native.init("../../xlat",t.error)) return 2;
    for (unsigned slot : {0u,1u,3u,4u}) for (unsigned character : {0u,4u,6u,7u,8u})
        for (unsigned variant = 0; variant < 8; ++variant) {
            int rc = t.run("choose_pal",[&](auto &m){
                auto *c = &m.cpu;
                const auto players = m.symbol("process_ptrs"), base = c->r[A13];
                wr_word(c,m.symbol("PSTATUS"),variant & 1 ? 3 : 1);
                wr_word(c,m.symbol("buddy_mode_on"),variant == 7);
                wr_word(c,m.symbol("player_pal_pref"),variant & 2 ? 7 : 4);
                wr_word(c,m.symbol("player_pal_pref")+16,1);
                for (unsigned i = 0; i < 6; ++i) {
                    const auto p = base + i*M::SPRCSIZ;
                    wr_long(c,players+i*32,i == 5 || ((variant & 4) && i == 1) ? 0 : p);
                    wr_word(c,p+P::WRESTLERNUM,i == 1 && variant == 1 ? 1 : character);
                    wr_word(c,p+P::PLYRNUM,i);
                }
                c->r[A13] = base + slot*M::SPRCSIZ;
                wr_word(c,c->r[A13]+P::PLYR_SIDE,slot & 1);
            });
            if (rc) return rc;
        }
    for (unsigned mask = 0; mask < 32; ++mask) {
        int rc = t.run("kill_smove_procs",[&](auto &m){
            auto *c = &m.cpu;
            const auto p = c->r[A13], base = m.symbol("PRCSTR");
            wr_long(c,m.symbol("ACTIVE"),mask ? base : 0);
            for (unsigned i = 0; i < 4; ++i) {
                const auto slot = base + i*M::PRCSIZ;
                wr_long(c,slot,i == 3 ? 0 : slot+M::PRCSIZ);
                wr_word(c,slot+M::PROCID,(mask >> i) & 1 ? eq::game::SMOVE_PID : 1);
                wr_long(c,slot+M::PA8,(i == 2 && !(mask & 16)) ? p+M::SPRCSIZ : p);
            }
        });
        if (rc) return rc;
    }
    for (unsigned character = 0; character < 9; ++character) {
        int rc = t.run("init_smoves",[&](auto &m){
            auto *c = &m.cpu;
            wr_long(c,m.symbol("ACTIVE"),c->r[A13]);
            wr_long(c,c->r[A13],0);
            wr_word(c,c->r[A13]+P::WRESTLERNUM,character);
        });
        if (rc) return rc;
    }
    for (unsigned first = 0; first < 9; ++first) for (unsigned second : {0u,first,8u}) {
        int rc = t.run("choose_buddies",[&](auto &m){
            wr_word(&m.cpu,m.symbol("index1"),first);
            wr_word(&m.cpu,m.symbol("index2"),second);
        });
        if (rc) return rc;
    }
    for (unsigned status : {1u,3u}) for (unsigned winner : {1u,2u}) for (unsigned streak = 0; streak < 4; ++streak) {
        int rc = t.run("loser_snd",[&](auto &m){
            wr_word(&m.cpu,m.symbol("PSTATUS"),status);
            wr_word(&m.cpu,m.symbol("match_winner"),winner);
            wr_word(&m.cpu,m.symbol("p1oldwinstreak"),streak & 1);
            wr_word(&m.cpu,m.symbol("p1oldwinstreak")+16,streak >> 1);
        });
        if (rc) return rc;
    }
    for (unsigned status : {1u,2u,3u}) for (int count : {9,8,5,1,0}) {
        int rc = t.run("wrestler_counter",[&](auto &m){
            wr_word(&m.cpu,m.symbol("PSTATUS"),status);
            wr_long(&m.cpu,m.symbol("wrestler_count_proc"),m.cpu.r[A13]);
        },count);
        if (rc) return rc;
    }
    for (unsigned free_slots : {0u,1u}) {
        int rc = t.run("wrestler_counter",[&](auto &m){
            auto *c = &m.cpu;
            const auto free = m.symbol("OFREE");
            if (free_slots) wr_long(c,rd_long(c,free),0);
            else wr_long(c,free,0);
        },9,2-free_slots);
        if (rc) return rc;
    }
    for (unsigned character : {0u,4u,6u,8u}) for (int shift : {-431,-430,-429,29,30,31}) {
        int rc = t.run("change_wrestler",[&](auto &m){
            auto *c = &m.cpu;
            const auto p = c->r[A13], pieces = m.symbol("SPRCSTR")+5*M::SPRCSIZ;
            wr_long(c,m.symbol("ACTIVE"),p);
            wr_long(c,p,0);
            wr_word(c,p+P::PLYRNUM,2);
            wr_word(c,p+P::NEW_WRESTLERNUM,character);
            wr_word(c,p+P::I_WILL_DIE,1);
            wr_long(c,p+P::OBJ_BASE,pieces);
            for (unsigned i = 0; i < eq::game::MAX_PIECES; ++i)
                wr_long(c,pieces+i*32,m.symbol("OBJSTR")+i*D::OBSIZ);
            wr_long(c,p+P::STATUS_FLAGS,0x3000000);
            for (auto offset : {P::OBJ_XVEL,P::OBJ_YVEL,P::OBJ_ZVEL}) wr_long(c,p+offset,0x80018002);
            wr_long(c,m.symbol("WORLDTLX"),(eq::ring::RING_X_CENTER+shift) << 16);
        });
        if (rc) return rc;
    }
    std::printf("%u original/native match roster comparisons\n",t.cases);
    return 0;
}
