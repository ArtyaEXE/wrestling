#include "../sound_writes.h"
#include "game/game.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace wwf::game {
bool register_confine(const SymbolLookup &,std::string &);
bool register_anim(const SymbolLookup &,std::string &);
}
int check_arena()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace R=eq::ring;
    machine::Machine original,port,task;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error) ||
        !task.init("../../xlat",error)) return 2;
    for (const auto &[name, slots] : {std::pair{"fall_back_tbl", 9u}, {"bncoff_gate", 20u}}) {
        const auto address = original.symbol(name);
        const auto offset = (address - machine::kRomBase) / 8;
        if (!address || offset + 4 * slots > original.rom.size()) return 2;
        for (auto *m : {&port, &task}) std::fill_n(m->rom.begin() + offset, 4 * slots, 0);
    }
    const auto blank=original.ram;
    unsigned rebounds=0, falls=0, clamped=0, rope_sounds=0, cases=0;
    enum Location { bottom, gate, side_rope, grounded_rope };
    constexpr auto second = eq::display::TSEC;
    for (auto location : {bottom,gate,side_rope,grounded_rope}) for (bool right : {false,true})
        for (int offset : {-5,-4,-1,0,1,4,5}) for (unsigned elapsed : {2*second-1,2*second,2*second+1,3*second-1,3*second,3*second+1}) {
            sound_bench::Output sounds[3];
            for (auto *m : {&original,&port,&task}) {
                m->ram=blank;
                game_ram_bytes=m->ram.data();
                gsp_native_clear();
                auto sym=[&](const char *n){return m->symbol(n);};
                auto &c=m->cpu;
                gsp_set_st(&c,0x30);
                for (unsigned j=0;j<32;++j) c.r[j]=0;
                const auto me=sym("SPRCSTR"), other=me+eq::mproc::SPRCSIZ;
                c.r[A13]=me;
                c.r[A12]=me+eq::mproc::SPRCSIZ-64;
                c.r[SP]=eq::sys::STCKST;
                sounds[m==&original ? 0 : m==&port ? 1 : 2].attach(*m);
                sound_bench::prepare(*m);
                wr_long(&c,sym("process_ptrs"),me);
                wr_long(&c,sym("process_ptrs")+32,other);
                wr_word(&c,other+P::PLYR_SIDE,1);
                wr_word(&c,sym("PSTATUS"),3);
                const auto health=sym("life_data")+eq::lifebar_asm::PLT_LIFE;
                wr_word(&c,health,99);
                wr_word(&c,me+P::ANI_SPEED,256);
                const bool at_rope = location==side_rope || location==grounded_rope;
                wr_word(&c,me+P::INRING,!at_rope);
                wr_word(&c,me+P::CLOSEST_NUM,1);
                wr_word(&c,me+P::PLYRMODE,location==gate ? P::MODE_RUNNING : P::MODE_NORMAL);
                const int x=location!=bottom ? (right ? 3000 : -1000) : int(R::RING_X_CENTER);
                wr_word(&c,me+P::OBJ_XPOSINT,x);
                wr_word(&c,me+P::OBJ_COLLX1,x-8);
                wr_word(&c,me+P::OBJ_COLLX2,x+8);
                wr_word(&c,me+P::OBJ_ZPOSINT,location!=bottom ? R::RING_Z_CENTER : R::ARENA_BOT+offset);
                auto facing = right ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT;
                if (location == gate) {
                    wr_word(&c, me + P::WRESTLERNUM, offset < 0 ? eq::sound_h::W_YOKO : eq::sound_h::W_BRET);
                    if (offset % 2) facing |= eq::game::MOVE_UP;
                }
                wr_word(&c,me+P::FACING_DIR,facing);
                wr_long(&c,sym("PCNT"),40);
                wr_long(&c,me+P::HIT_GATE_TIME,40-elapsed);
                if (at_rope) {
                    wr_long(&c,me+P::ATTACH_PROC,other);
                    wr_long(&c,other+P::ATTACH_PROC,me);
                    wr_word(&c,me+P::OBJ_YPOSINT,location==side_rope ? 40 : 0);
                    wr_long(&c,me+P::OBJ_XVEL,right ? 0xfffc0000u : 0x40000u);
                    for (unsigned side=0;side<4;++side)
                        wr_long(&c,sym("front_rproc")+side*32,other+(side+1)*eq::mproc::SPRCSIZ);
                }
                const auto entry=sym("confine_wrestler");
                if (m!=&original && (!register_confine(sym,error) || !register_anim(sym,error))) return 2;
                if (m==&task) {
                    c.running_slice = GSP_DIRECT_TASK;
                    // Preserve the caller depth that the original's climb and fall effects still observe.
                    const Frame frame(&c);
                    update_wrestler_bounds(&c,me);
                    if (c.stop) return 1;
                    continue;
                }
                if (!call(&c,entry)) return m==&original ? 2 : 1;
                if (m==&port && !gsp_native_find(entry)->calls) return 2;
                if (m==&original) {
                    if (location==side_rope) {
                        if (sounds[0].writes.empty()) return 2;
                        ++rope_sounds;
                    } else if (location==grounded_rope) {
                        if (!sounds[0].writes.empty()) return 2;
                    } else if (location==gate) {
                        if (rd_long(&c,me+P::HIT_GATE_TIME)!=40) return 2;
                        if (elapsed<3*eq::display::TSEC) ++falls; else ++rebounds;
                    } else if (offset>0) {
                        if (rd_word(&c,me+P::OBJ_ZPOSINT)!=R::ARENA_BOT) return 2;
                        ++clamped;
                    }
                }
            }
            const auto stack=(eq::sys::STCKST-machine::kRamBase)/8;
            for (auto *m : {&port,&task}) {
                if (!std::equal(original.ram.begin(),original.ram.begin()+stack-256,m->ram.begin()) ||
                    !std::equal(original.ram.begin()+stack,original.ram.end(),m->ram.begin()+stack) ||
                    sounds[0].writes!=sounds[m==&port ? 1 : 2].writes) {
                    std::fprintf(stderr,"arena location %d right %d offset %d elapsed %u task %d\n",
                                 location,right,offset,elapsed,m==&task);
                    const auto first = std::mismatch(original.ram.begin(),original.ram.begin()+stack-256,m->ram.begin());
                    if (first.first != original.ram.begin()+stack-256)
                        std::fprintf(stderr,"arena RAM at %08x expected %02x got %02x\n",
                                     machine::kRamBase + 8 * unsigned(first.first - original.ram.begin()),
                                     *first.first,*first.second);
                    std::fprintf(stderr,"arena sound writes %zu/%zu\n",sounds[0].writes.size(),sounds[m==&port ? 1 : 2].writes.size());
                    return 1;
                }
            }
            ++cases;
        }
    std::printf("%u arena cases, %u bottom clamps, %u gate falls, %u gate rebounds, %u held-rope sounds\n",cases,clamped,falls,rebounds,rope_sounds);
    const std::string label = "rope_command: side bounce restarted the task directly";
    const auto report = native::report();
    const auto at = report.find(label);
    if (at == std::string::npos || std::strtoul(report.c_str() + at + label.size(), nullptr, 10) != rope_sounds) return 1;
    return clamped && falls && rebounds && rope_sounds ? 0 : 2;
}
