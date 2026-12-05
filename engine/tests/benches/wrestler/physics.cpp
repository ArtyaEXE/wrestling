#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game { bool register_wrestler(const SymbolLookup &, std::string &); }

int check_physics()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine orig, port, task;
    std::string error;
    if (!orig.init("../../xlat",error) || !port.init("../../xlat",error) || !task.init("../../xlat",error)) return 2;
    const auto blank = orig.ram;
    unsigned stopped = 0, capped = 0, expired = 0, cases = 0;
    enum Operation { edge, gravity, recovery };
    for (auto operation : {edge, gravity, recovery}) for (unsigned i = 0; i < 192; ++i) {
        for (auto *m : {&orig, &port, &task}) {
            if (m == &task && operation != gravity) continue;
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            m->ram = blank;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (unsigned n=0; n<32; ++n) c.r[n] = 0x12340000+n;
            const auto me = sym("SPRCSTR"), other = me + eq::mproc::SPRCSIZ;
            c.r[A13] = me;
            c.r[SP] = eq::sys::STCKST;
            const int delta[] = {-1, 0, 1};
            const bool left = (i & 8) != 0;
            const int world = (i & 64) ? 900 : -100;
            const int limit = world+200+(left ? -185 : 185);
            wr_long(&c,sym("process_ptrs"),me);
            wr_long(&c,sym("process_ptrs")+32,other);
            wr_word(&c,sym("PSTATUS"),i%7 == 0 ? 1 : 3);
            wr_long(&c,sym("WORLDTLX"),static_cast<uint32_t>(world)<<16);
            wr_word(&c,sym("allow_offscrn"),i%3);
            wr_word(&c,other+P::INRING,i & 32);
            wr_word(&c,me+P::INRING,i & 2);
            wr_word(&c,me+P::OBJ_XPOSINT,limit+delta[i%3]);
            wr_word(&c,other+P::OBJ_XPOSINT,world+200);
            wr_long(&c,me+P::OBJ_XVEL,(i & 4) ? -65536 : 65536);
            wr_word(&c,me+P::PLYRMODE,P::MODE_RUNNING);
            wr_word(&c,me+P::CLIMBING_THRU,i & 16);
            wr_word(&c,me+P::OBJ_YPOSINT,600);
            wr_long(&c,me+P::OBJ_YVEL,0xff000100u+delta[i%3]);
            wr_long(&c,me+P::OBJ_GRAVITY,256);
            wr_word(&c,me+P::ANIMODE,(i & 1) ? 1u<<eq::anim::MODE_NOGRAVITY_BIT : 0);
            if (operation == gravity && i % 7 == 0) {
                wr_word(&c,me+P::GROUND_Y,eq::ring::MAT_Y);
                wr_word(&c,me+P::OBJ_YPOSINT,eq::ring::MAT_Y + delta[i%3]);
                wr_long(&c,me+P::OBJ_YVEL,0);
                if (i & 8) {
                    wr_long(&c,me+P::ATTACH_PROC,other);
                    wr_long(&c,other+P::ATTACH_PROC,me);
                    wr_word(&c,me+P::ANIMODE,(i & 1) ? 1u<<eq::anim::MODE_GHOST_BIT : 0);
                }
            }
            wr_word(&c,me+P::OBJ_ZPOSINT,eq::ring::RING_TOP+10);
            wr_word(&c,sym("HALT"),i%13 == 0);
            const unsigned ticks = i%6;
            wr_word(&c,me+P::GETUP_TIME,ticks);
            wr_long(&c,sym("match_time"),(i&4) ? 0 : 51);
            wr_word(&c,me+P::DELAY_METER,i&8);
            wr_word(&c,me+P::DRN_BUTDT,i&2);
            wr_word(&c,me+P::STATUS_FLAGS,i&16 ? P::M_PRESS_LAST : 0);
            wr_word(&c,me+P::PLYR_TYPE,i&32 ? P::PTYPE_DRONE : 0);
            wr_word(&c,me+P::PLYRNUM,i&1);
            wr_long(&c,sym("switches_down"),i&2 ? 0x30671234u : 0);
            wr_word(&c,me+P::PLYR_DIZZY,1);
            wr_word(&c,me+P::STARS_FLAG,1);
            if (m != &orig && !register_wrestler(sym,error)) return 2;
            if (m == &task) {
                c.r[A13] = 0;
                integrate_wrestler_velocity(&c, me);
                continue;
            }
            if (operation == recovery) {
                if (m == &port) update_getup_timer(&c);
                else {
                    // This update is inline at the end of wrestler_main. Stop at the next tick.
                    c.pc = sym("__blk418#skp6");
                    const auto next_tick = sym("WRESTLE::__blk418#loop");
                    if (!c.pc || !next_tick) return 2;
                    for (unsigned step=0; c.pc!=next_tick && !c.stop && step<256; ++step) gsp_run(&c,1);
                    if (c.stop || c.pc!=next_tick) return 2;
                    if (ticks && (i&4)) {
                        if (rd_word(&c,me+P::GETUP_TIME)!=0) return 2;
                        ++expired;
                    }
                }
            } else {
                const auto target = sym(operation == gravity ? "wrestler_veladd" : "keep_onscreen");
                if (!target || !call(&c,target)) return m == &orig ? 2 : 1;
                if (m == &port && !gsp_native_find(target)->calls) return 2;
                if (m == &orig) {
                    stopped += operation == edge && rd_word(&c,me+P::PLYRMODE) == P::MODE_NORMAL;
                    capped += operation == gravity && delta[i%3] < 0 && rd_long(&c,me+P::OBJ_YVEL)==0xff000000u;
                }
            }
        }
        const auto stack = (eq::sys::STCKST - machine::kRamBase)/8;
        if (!std::equal(orig.cpu.r,orig.cpu.r+32,port.cpu.r) ||
            !std::equal(orig.ram.begin(),orig.ram.begin()+stack-256,port.ram.begin()) ||
            !std::equal(orig.ram.begin()+stack,orig.ram.end(),port.ram.begin()+stack) ||
            (operation == gravity &&
             (!std::equal(orig.ram.begin(),orig.ram.begin()+stack-256,task.ram.begin()) ||
              !std::equal(orig.ram.begin()+stack,orig.ram.end(),task.ram.begin()+stack)))) {
            std::fprintf(stderr,"wrestler operation %u case %u\n",unsigned(operation),i);
            return 1;
        }
        ++cases;
    }
    std::printf("%u cases, %u runners stopped, %u falls capped, %u recoveries cancelled at time zero\n",
                cases,stopped,capped,expired);
    return stopped && capped && expired ? 0 : 2;
}
