#include "../process_pool.h"
#include "game/game.h"
#include "game/lifebar.h"
#include "game/particles.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_hits(const SymbolLookup &, std::string &);
bool register_reactions(const SymbolLookup &, std::string &);
bool register_anim(const SymbolLookup &, std::string &);
}

int check_rules()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    namespace S = eq::special;
    namespace L = eq::lifebar_asm;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    for (const auto &[name, slots] : {std::pair{"__blk235#splat_tbl", 3u}, {"hitblock_tbl", 9u},
                                      {"head_hit2_sand_tbl", 9u}, {"body_hit2_tbl", 9u}}) {
        const auto address = port.symbol(name);
        const auto offset = (address - machine::kRomBase) / 8;
        if (!address || offset + 4 * slots > port.rom.size()) return 2;
        std::fill_n(port.rom.begin() + offset, 4 * slots, 0);
    }
    const auto blank = original.ram;
    unsigned hits = 0, rejected = 0, object_hits = 0, projectile_hits = 0, warnings = 0, knockouts = 0, cases = 0;
    enum Rule { normal, pinned, pinning, ropes, combo, combo_target, puppet, puppet2, objects,
                projectile_wrestler, projectile_holding, projectile_wounded };
    for (auto rule : {normal,pinned,pinning,ropes,combo,combo_target,puppet,puppet2,objects,
                      projectile_wrestler,projectile_holding,projectile_wounded})
        for (unsigned i=0; i<24; ++i) {
            for (auto *m : {&original,&port}) {
                m->ram = blank;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                auto sym = [&](const char *s) { return m->symbol(s); };
                const auto me=sym("SPRCSTR"), other=me+eq::mproc::SPRCSIZ, roster=sym("process_ptrs");
                const bool projectile_contact = rule >= projectile_wrestler;
                const auto held = other + 2 * eq::mproc::SPRCSIZ;
                const auto id = i % 3;
                const bool blocking = id == 2 && (rule != projectile_wounded || (i & 4));
                const auto starting_life = rule != projectile_wounded ? L::LIFE_MAX : (i & 8) ? 31u : 1u;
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
                } else if (projectile_contact) {
                    const auto projectile = other + eq::mproc::SPRCSIZ;
                    process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                    wr_long(&c, sym("ACTIVE"), me);
                    wr_long(&c, me, other);
                    wr_long(&c, other, projectile);
                    wr_long(&c, projectile, 0);
                    const auto side = (i / 3) % 3;
                    const bool mirrored = (i & 2) != 0;
                    const unsigned gap = i % 4 == 0;
                    constexpr const char *lists[] = {"plyr1_objlist", "plyr2_objlist", "neutral_objlist"};
                    wr_long(&c, sym(lists[side]), projectile);
                    wr_word(&c, projectile + S::SP_PLYR_SIDE, side == 2 ? 0xffff : side);
                    wr_word(&c, projectile + S::SP_ID, id);
                    wr_long(&c, projectile + S::SP_WRESPROC, me);
                    wr_long(&c, projectile + S::SP_OBJ, sym("OBJSTR"));
                    wr_word(&c, projectile + S::SP_OBJCONTROL, mirrored ? eq::display::M_FLIPH : 0);
                    wr_word(&c, projectile + S::SP_OBJ_XPOSINT, mirrored ? 45 + gap : 15 - gap);
                    wr_word(&c, projectile + S::SP_OBJ_ZPOSINT, 8);
                    wr_word(&c, projectile + S::SP_WIDTH, 10);
                    wr_word(&c, projectile + S::SP_HEIGHT, 8);
                    wr_word(&c, projectile + S::SP_DEPTH, 6);
                    wr_long(&c, sym("PCNT"), 0x12345);
                    wr_long(&c, sym("speed_adjustment"), 1u << 16);
                    if (rule == projectile_wounded) wr_word(&c, sym("PSTATUS"), 1);
                    wr_long(&c, roster, me);
                    const auto slot = rule == projectile_wounded ? 1u : 1 + i % (eq::game::NUM_WRES - 1);
                    wr_long(&c, roster + 32 * slot, other);
                    wr_word(&c, me + P::ANIMODE, N::MODE_NOCOLLIS);
                    wr_word(&c, other + P::PLYRNUM, 1);
                    wr_word(&c, other + P::PLYR_SIDE, 1);
                    wr_word(&c, other + P::PLYRMODE, blocking ? P::MODE_BLOCK : P::MODE_NORMAL);
                    wr_word(&c, other + P::OBJ_COLLX1, 25);
                    wr_word(&c, other + P::OBJ_COLLX2, 35);
                    wr_word(&c, other + P::OBJ_COLLY1, 2);
                    wr_word(&c, other + P::OBJ_COLLY2, 12);
                    wr_word(&c, other + P::OBJ_COLLZ1, 7);
                    wr_word(&c, other + P::OBJ_COLLZ2, 12);
                    wr_word(&c, sym("life_data") + L::PLT_SIZE + L::PLT_LIFE, starting_life);
                    if (rule == projectile_holding) {
                        wr_long(&c, other + P::ATTACH_PROC, held);
                        wr_long(&c, held + P::ATTACH_PROC, other);
                        wr_word(&c, held + P::WRESTLERNUM, 2);
                        wr_word(&c, held + P::PLYRMODE, i & 1 ? P::MODE_HEADHELD : P::MODE_INAIR);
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
                if (m==&port && projectile_contact &&
                    (!register_anim(sym,error) || !register_life_data(sym,error))) return 2;
                const auto target=sym("check_collisions");
                const auto calls_before = c.sync_calls;
                const auto instructions_before = c.executed;
                std::vector<uint32_t> calls;
                gsp_call_profile profile{&calls, [](void *user, uint32_t address) {
                    static_cast<std::vector<uint32_t> *>(user)->push_back(address);
                }};
                if (m == &port) c.call_profile = &profile;
                if (!target || !call(&c,target)) return m==&original ? 2 : 1;
                c.call_profile = nullptr;
                if (m==&port && !gsp_native_find(target)->calls) return 2;
                if (m==&port && (rule==objects || projectile_contact) &&
                    (c.sync_calls != calls_before + 1 || c.executed != instructions_before)) {
                    std::fprintf(stderr,"Projectile contact used the virtual CPU, rule %u sample %u, calls:", unsigned(rule), i);
                    for (const auto address : calls) std::fprintf(stderr, " %08x", address);
                    std::fputc('\n', stderr);
                    return 1;
                }
                if (m==&original) {
                    if (rule==objects) {
                        const bool consumed=!rd_long(&c,sym("plyr1_objlist")) && !rd_long(&c,sym("plyr2_objlist"));
                        if (consumed!=(i%3!=2)) return 2;
                        object_hits+=consumed;
                    } else if (projectile_contact) {
                        const bool accepted = i % 4 != 0;
                        const bool contacted = rd_long(&c, me + P::LAST_HIT_TIME) == 0x12345;
                        if (contacted != accepted || (id == 2 && rd_word(&c, me + P::USR_VAR2) != (accepted && blocking ? 8u : 0u))) {
                            std::fprintf(stderr,"original projectile contact sample %u gave hit %d and blocked depth %u\n",
                                         i, contacted, rd_word(&c, me + P::USR_VAR2));
                            return 2;
                        }
                        if (rule == projectile_wounded && accepted && id != 0 && !blocking) {
                            const auto life = rd_word(&c, sym("life_data") + L::PLT_SIZE + L::PLT_LIFE);
                            warnings += starting_life == 31 && life <= 30 && life > 0;
                            knockouts += starting_life == 1 && rd_word(&c, other + P::PLYRMODE) == P::MODE_DEAD;
                        }
                        if (rule == projectile_holding &&
                            (rd_long(&c, other + P::ATTACH_PROC) != (accepted ? 0 : held) ||
                             rd_long(&c, held + P::ATTACH_PROC) != (accepted ? 0 : other) ||
                             (rd_long(&c, held + P::ANIBASE) != 0) != accepted)) {
                            std::fprintf(stderr, "original projectile sample %u left the wrong hold or animation\n", i);
                            return 2;
                        }
                        projectile_hits += contacted;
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
    std::printf("%u contact cases matched: %u accepted attacks, %u rejections, %u projectile pairs and %u projectile hits "
                "(%u danger thresholds, %u knockouts)\n",
                cases,hits,rejected,object_hits,projectile_hits,warnings,knockouts);
    return hits && rejected && object_hits && projectile_hits && warnings && knockouts ? 0 : 2;
}
