#include "../machine_compare.h"
#include "xlat/eq.h"
#include <string_view>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;
namespace M = eq::mproc;
using std::string_view;

struct Round {
    machine::Machine original, port;
    std::string error;
    unsigned cases = 0;

    template<class Setup>
    int compare(const char *routine, unsigned variant, Setup setup)
    {
        for (auto *m : {&original,&port}) {
            gsp_native_clear();
            if (!m->load_state("match_loop.state")) return 2;
            game_ram_bytes = m->ram.data();
            auto sym = [&](const char *name){return m->symbol(name);};
            auto &c = m->cpu;
            gsp_set_st(&c,variant & 1 ? 0xf0000030 : 0x30);
            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x84621000+i;
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = rd_long(&c,sym("process_ptrs"));
            if (!c.r[A13]) return 2;
            c.r[A12] = c.r[A13]+M::SPRCSIZ-32;
            c.r[A1] = c.r[A10] = 0;
            setup(*m);
            if (m == &port && !native::register_all(sym,error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
            const auto pc = sym(routine);
            if (!call(&c,pc)) { std::fprintf(stderr,"%s %u stopped at %08x\n",routine,variant,c.pc); return 1; }
            if (m == &port && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
        }
        if (!machine_comparison::same(original,port) || original.cmos != port.cmos) {
            std::fprintf(stderr,"%s case %u ST %08x/%08x\n",routine,variant,gsp_get_st(&original.cpu),gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
        return 0;
    }
};
}

int check_resets()
{
    Round b;
    if (!b.original.init("../../xlat", b.error) || !b.port.init("../../xlat", b.error) ||
        !b.port.bind_process_pool(b.error) || !b.port.bind_roster(b.error) || !b.port.bind_fighter_motion(b.error))
        return 2;
    for (const char *name : {"CLEAR_PROCESSES","set_process_ptr","set_process_ptr2","init_reduce_bog","init_scroller",
                             "reset_smoves","init_joystat","init_joy_dtime","update_positions","update_links",
                             "wrestler_friction","get_leap","shake_all_ropes"}) {
        for (unsigned v = 0; v < 12; ++v) {
            int rc = b.compare(name,v,[&](auto &m) {
                auto *c = &m.cpu;
                const auto p = c->r[A13], roster = m.symbol("process_ptrs"), opp = rd_long(c,roster+64);
                c->r[A1] = c->r[A10] = v % G::NUM_WRES;
                c->r[A0] = p;
                c->r[A9] = v & 1;
                c->r[A11] = v % 9;
                if (string_view(name) == "CLEAR_PROCESSES") {
                    const auto pieces = m.symbol("wres0_objs");
                    for (unsigned i = 0; i < G::NUM_WRES*G::MAX_PIECES; ++i) wr_long(c,pieces+i*32,p+i);
                }
                if (string_view(name) == "init_reduce_bog")
                    for (unsigned i = 0; i < G::NUM_WRES; ++i) wr_long(c,roster+i*32,(v+i)%4 ? p : 0);
                wr_word(c,m.symbol("NUM_OPPS"),v % 4);
                wr_word(c,p+P::ANIMODE,v & 1 ? eq::anim::MODE_FRICTION : 0);
                wr_word(c,p+P::OBJ_FRICTION,4);
                const int velocities[] = {0,-3,3,-8,8,4};
                wr_long(c,p+P::OBJ_XVEL,velocities[v%6]);
                wr_long(c,p+P::OBJ_ZVEL,v & 2 ? 7 : 0);
                wr_word(c,p+P::GROUND_Y,(v & 1) ? -3 : 15);
                wr_word(c,p+P::MOVE_DIR,v);
                wr_word(c,p+P::NEW_FACING_DIR,v & 1 ? G::MOVE_DOWN_LEFT : G::MOVE_UP_RIGHT);
                wr_long(c,p+P::ATTACH_PROC,v & 1 ? opp : 0);
                if (opp) wr_long(c,opp+P::ATTACH_PROC,v & 2 ? p : 0);
                if (string_view(name) == "reset_smoves") {
                    auto list = m.symbol("PRCSTR");
                    wr_long(c,m.symbol("ACTIVE"),v ? list : 0);
                    for (unsigned i = 0; i < 3; ++i) {
                        auto item = list+i*M::PRCSIZ;
                        wr_long(c,item,i==2 ? 0 : item+M::PRCSIZ);
                        wr_word(c,item+M::PROCID,(v >> i) & 1 ? G::SMOVE_PID : 4);
                        wr_word(c,item+M::PTIME,90);
                        wr_long(c,item+P::SM_RESET_ADDRESS,123+i);
                    }
                }
            });
            if (rc) return rc;
        }
    }
    for (const char *name : {"calc_closest","calc_closest2","auto_pin_check"}) for (unsigned v = 0; v < 48; ++v) {
        int rc = b.compare(name,v,[&](auto &m){
            auto *c = &m.cpu;
            const auto table = m.symbol("process_ptrs"), base = m.symbol("SPRCSTR");
            for (unsigned i = 0; i < G::NUM_WRES; ++i) {
                auto p = base+i*M::SPRCSIZ;
                wr_long(c,table+i*32,(i == 0 || i == 2 || (i == 6 && (v&4))) ? p : 0);
                wr_word(c,p+P::PLYRNUM,i);
                wr_word(c,p+P::PLYR_SIDE,i == 0 || (i==6 && (v&8)) ? 0 : 1);
                wr_word(c,p+P::OBJ_XPOSINT,300+7*i*(v&1 ? -1 : 1));
                wr_word(c,p+P::OBJ_ZPOSINT,900-i);
                wr_word(c,p+P::OBJ_YPOSINT,i*2);
                wr_word(c,p+P::INRING,i==6 && (v&2));
                wr_word(c,p+P::PLYRMODE,i==0 ? P::MODE_RUNNING : (v%3 ? P::MODE_DEAD : P::MODE_ONGROUND));
                wr_long(c,p+P::STATUS_FLAGS,i && (v%7==0) ? P::M_ZOMBIE : 0);
            }
            c->r[A13] = base;
            wr_word(c,base+P::CLOSEST_NUM,2);
            wr_word(c,base+P::FACING_DIR,G::MOVE_DOWN_RIGHT);
            wr_word(c,base+P::COMBO_COUNT,v&4);
            wr_long(c,base+P::WHOIHIT,base+6*M::SPRCSIZ);
            wr_word(c,base+P::AUTO_PIN_CNTDOWN,3*eq::display::TSEC-2+(v%3));
            wr_word(c,base+P::ANIMODE,v&2 ? eq::anim::MODE_UNINT : 0);
            wr_word(c,m.symbol("in_finish_move"),v%11==0);
            wr_word(c,m.symbol("royal_rumble"),v%13==0);
            wr_word(c,m.symbol("PCNT"),v);
        });
        if (rc) return rc;
    }
    for (const char *name : {"ani_init","reset_start","reset_wrestle","reset_for_round",
                             "move_wrestler","reset_start2","reset_wrestle2","reset_for_round2"}) {
        for (unsigned v = 0; v < 8; ++v) {
            int rc = b.compare(name,v,[&](auto &m) {
                auto *c = &m.cpu;
                const auto table=m.symbol("process_ptrs"), slot = v&1 ? 2u : 0u;
                const auto p = c->r[A13] = rd_long(c,table+slot*32);
                c->r[A1] = c->r[A10] = slot;
                wr_word(c,p+P::WRESTLERNUM,v==7 ? 8 : v);
                wr_word(c,p+P::PLYR_SIDE,v&1);
                wr_word(c,p+P::IMMOBILIZE_TIME,73);
                wr_word(c,p+P::PLYR_DIZZY_CNT,13);
                wr_long(c,p+P::OBJ_YVEL,v&2 ? 30u<<16 : 0);
                wr_long(c,p+P::STATUS_FLAGS,P::SF_RESET_MASK | P::M_ZOMBIE);
                wr_word(c,m.symbol("hyper_speed_on"),v&2);
                wr_word(c,m.symbol("HALT"),1);
                wr_word(c,m.symbol("PCNT"),v ? 537 : 0);
                wr_word(c,m.symbol("current_round"),2);
                if (string_view(name)=="reset_start" && slot) wr_word(c,rd_long(c,table)+P::PLYR_SIDE,1);
            });
            if (rc) return rc;
        }
    }
    std::printf("%u original/native round and movement comparisons\n",b.cases);
    return 0;
}
