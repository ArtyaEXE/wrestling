#include "game/game.h"
#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_hits(const SymbolLookup &, std::string &);
bool register_reactions(const SymbolLookup &, std::string &);
}

int check_rules()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    namespace S = eq::special;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto blank = original.ram;
    unsigned hits = 0, rejected = 0, object_hits = 0, cases = 0;
    enum Rule { normal, pinned, pinning, ropes, combo, combo_target, puppet, puppet2, objects };
    for (auto rule : {normal,pinned,pinning,ropes,combo,combo_target,puppet,puppet2,objects})
        for (unsigned i=0; i<24; ++i) {
            for (auto *m : {&original,&port}) {
                m->ram = blank;
                gsp_ram = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                auto sym = [&](const char *s) { return m->symbol(s); };
                const auto me=sym("SPRCSTR"), other=me+eq::mproc::SPRCSIZ, roster=sym("process_ptrs");
                gsp_set_st(&c,0x30);
                c.r[SP]=eq::sys::STCKST;
                c.r[A13]=sym("ACTIVE");
                for (unsigned n=0; n<eq::game::NUM_WRES; ++n) wr_long(&c,roster+32*n,0);
                wr_word(&c,sym("round_tickcount"),i&1);
                if (rule==objects) {
                    for (unsigned side=0; side<2; ++side) {
                        const auto item=side ? other : me;
                        wr_long(&c,sym(side ? "plyr2_objlist" : "plyr1_objlist"),item);
                        wr_word(&c,item+S::SP_PLYR_SIDE,side);
                        wr_word(&c,item+S::SP_ID,(side+i)%3);
                        wr_long(&c,item+S::SP_OBJ,sym("OBJSTR")+side*eq::display::OBSIZ);
                        wr_word(&c,item+S::SP_OBJ_XPOSINT,side ? 10+i%3-1 : 0);
                        wr_word(&c,item+S::SP_WIDTH,10);
                        wr_word(&c,item+S::SP_HEIGHT,4);
                        wr_word(&c,item+S::SP_DEPTH,4);
                    }
                } else {
                    const bool mirrored = (i & 2) != 0;
                    wr_long(&c,roster,me);
                    wr_long(&c,roster+32*(1+i%(eq::game::NUM_WRES-1)),other);
                    wr_word(&c,me+P::ANIMODE,1u<<N::MODE_CHECKHIT_BIT);
                    wr_word(&c,me+P::ATTACK_MODE,rule==puppet ? P::AMODE_PUPPET : rule==puppet2 ? P::AMODE_PUPPET2 : P::AMODE_RUN);
                    wr_word(&c,me+P::OBJ_ATTWIDTH,11);
                    wr_word(&c,me+P::OBJ_ATTHEIGHT,8);
                    wr_word(&c,me+P::OBJ_ATTDEPTH,20);
                    if (mirrored) {
                        wr_word(&c,me+P::OBJ_CONTROL,eq::display::M_FLIPH);
                        wr_word(&c,me+P::OBJ_XPOSINT,24);
                    }
                    wr_word(&c,other+P::OBJ_COLLX1,mirrored ? 1 : 10+i%3);
                    wr_word(&c,other+P::OBJ_COLLX2,mirrored ? 14-i%3 : 30);
                    wr_word(&c,other+P::OBJ_COLLY2,9);
                    wr_word(&c,other+P::OBJ_COLLZ2,21);
                    // A valid box hit can still miss in REACT1: non-Yokozuna run hits require |dz| <= 2.
                    wr_word(&c,other+P::OBJ_ZPOSINT,8);
                    wr_word(&c,other+P::PLYR_SIDE,1);
                    wr_word(&c,other+P::PLYRMODE,rule==puppet || rule==puppet2 ? P::MODE_DEAD : P::MODE_NORMAL);
                    wr_word(&c,other+P::STATUS_FLAGS,rule==pinned || rule==pinning ? 1u<<P::B_PINNED : 0);
                    wr_word(&c,me+P::STATUS_FLAGS,rule==pinning ? 1u<<P::B_DID_PIN : 0);
                    wr_word(&c,other+P::INRING,rule==ropes);
                    wr_word(&c,me+P::COMBO_COUNT,rule==combo || rule==combo_target);
                    wr_long(&c,me+P::WHOIHIT,rule==combo_target ? other : me);
                }
                if (m==&port && (!register_hits(sym,error) || !register_reactions(sym,error) ||
                                !register_particle_animation(sym,error))) return 2;
                const auto target=sym("check_collisions");
                const auto calls_before = c.sync_calls;
                const auto instructions_before = c.executed;
                if (!target || !call(&c,target)) return m==&original ? 2 : 1;
                if (m==&port && !gsp_native_find(target)->calls) return 2;
                if (m==&port && rule==objects && (c.sync_calls != calls_before + 1 || c.executed != instructions_before)) {
                    std::fprintf(stderr,"Projectile pair used the virtual CPU, sample %u\n", i);
                    return 1;
                }
                if (m==&original) {
                    if (rule==objects) {
                        const bool consumed=!rd_long(&c,sym("plyr1_objlist")) && !rd_long(&c,sym("plyr2_objlist"));
                        if (consumed!=(i%3!=2)) return 2;
                        object_hits+=consumed;
                    } else {
                        const bool accepted=(rd_word(&c,me+P::ANIMODE)&N::MODE_STATUS)!=0;
                        const bool allowed=rule==normal || rule==pinning || rule==combo_target;
                        if (accepted!=(allowed && i%3!=2)) return 2;
                        hits+=accepted;
                        rejected+=!accepted;
                    }
                }
            }
            const auto stack=(eq::sys::STCKST-machine::kRamBase)/8;
            for (const auto &[begin, end] : {std::pair<size_t, size_t>{0, stack - 256}, {stack, original.ram.size()}}) {
                const auto mismatch = std::mismatch(original.ram.begin() + begin, original.ram.begin() + end, port.ram.begin() + begin);
                if (mismatch.first == original.ram.begin() + end) continue;
                const auto address = machine::kRamBase + 8 * static_cast<uint32_t>(mismatch.first - original.ram.begin());
                std::fprintf(stderr,"contact rule %u sample %u, RAM %08x: %02x/%02x\n",
                             unsigned(rule), i, address, *mismatch.first, *mismatch.second);
                return 1;
            }
            ++cases;
        }
    std::printf("%u contact cases matched: %u accepted attacks, %u rejections, %u projectile pairs consumed\n",
                cases,hits,rejected,object_hits);
    return hits && rejected && object_hits ? 0 : 2;
}
