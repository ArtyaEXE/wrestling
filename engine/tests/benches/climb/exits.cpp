#include "../machine_compare.h"
#include "game/climb.h"
#include "xlat/eq.h"
#include <string_view>

namespace wwf::game {
bool register_climb(const SymbolLookup &, std::string &);
bool register_walk(const SymbolLookup &, std::string &);
bool register_wrestle_leaves(const SymbolLookup &, std::string &);
bool register_anim(const SymbolLookup &, std::string &);
bool register_images(const SymbolLookup &, std::string &);
bool register_strikes(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace R = eq::ring;
namespace G = eq::game;

bool has_typed_entry(std::string_view name)
{
    return name.substr(0, 9) == "ck_climb_" || name == "climb_turnbuckle" || name == "set_tbukl_confine" ||
           name == "__blk204#climb" || name == "__blk209#jump_in" || name == "__blk185#climb" ||
           name == "__blk373#dorun_flung";
}

bool invoke_typed_entry(machine::Machine &m, std::string_view name)
{
    auto *c = &m.cpu;
    const auto fighter = c->r[A13];
    if (name == "climb_turnbuckle") {
        const auto attempt = apply_turnbuckle_climb(c, fighter, c->r[A0]);
        c->c = attempt.climbing;
        if (attempt.ok && !attempt.climbing) {
            c->r[A4] = attempt.walk_input;
            if (attempt.approach) c->r[A3] = *attempt.approach;
        }
        return attempt.ok;
    }
    if (name == "set_tbukl_confine") {
        apply_turnbuckle_bounds(c, fighter);
        return true;
    }
    if (name.substr(0, 9) == "ck_climb_") {
        const auto edge = name.substr(name.rfind('_') + 1);
        const auto rope = edge == "side" ? ExitRope::side : edge == "top" ? ExitRope::top : ExitRope::bottom;
        const auto crossing = name.substr(9, 2) == "in" ? RopeCrossing::enter : RopeCrossing::leave;
        const auto result = apply_rope_crossing(c, fighter, rope, crossing, c->r[A7]);
        c->r[A7] = result.blocked_directions;
        return result.ok;
    }
    const auto first = fighter_animation_exit_symbols.begin(), last = fighter_animation_exit_symbols.end();
    const auto exit = std::find(first, last, name);
    return exit != last && apply_wait_animation(c, fighter, static_cast<FighterAnimationExit>(exit - first));
}

bool prepare(machine::Machine &m, bool native)
{
    gsp_native_clear();
    if (!m.load_state("ladder.state")) return false;
    game_ram_bytes = m.ram.data();
    m.cpu.st_rest &= ~GSP_ST_IE;
    m.cpu.r[A13] = m.symbol("SPRCSTR");
    m.cpu.r[A3] = 0x80000043;
    auto sym = [&](const char *name){ return m.symbol(name); };
    std::string error;
    return !native || (register_climb(sym, error) && register_wrestle_leaves(sym, error) && register_walk(sym, error)
                       && register_anim(sym, error) && register_images(sym, error));
}

template<class Setup>
int compare(machine::Machine &a, machine::Machine &b, machine::Machine &direct, const char *entry, int index,
            Setup setup, bool finish_turn = false)
{
    for (auto *m : {&a, &b}) {
        if (!prepare(*m, m == &b)) return 2;
        setup(*m);
        const auto pc = m->symbol(entry);
        if (!call(&m->cpu, pc)) {
            std::fprintf(stderr, "%s %d failed to return at %08x\n", entry, index, m->cpu.pc);
            return m == &a ? 2 : 1;
        }
        if (m == &b && (!gsp_native_find(pc) || !gsp_native_find(pc)->calls)) return 2;
        if (finish_turn) {
            auto *c = &m->cpu;
            const auto callback = rd_long(c, c->r[A13] + P::CODE_ADDR);
            if (callback != m->symbol("__blk204#climb")) return 2;
            const auto mode = m->symbol("BAM::mode_waitanim");
            if (m == &b) {
                const auto sym = [&](const char *name) { return m->symbol(name); };
                std::string error;
                if (!register_strikes(sym, error) || !is_move_handler(mode)) return 2;
            }
            const auto before = c->sync_calls;
            if (!call(c, mode) || rd_word(c, c->r[A13] + P::PLYRMODE) != P::MODE_WAITANIM) return 1;
            const auto animation = c->r[A13] + P::ANIMODE;
            wr_word(c, animation, rd_word(c, animation) | (1u << eq::anim::MODE_END_BIT));
            if (!call(c, mode) || c->sync_calls != before + 2 ||
                rd_word(c, c->r[A13] + P::PLYRMODE) != P::MODE_NORMAL) return 1;
        }
    }
    if (!machine_comparison::same(a, b)) {
        std::fprintf(stderr, "%s case %d status %08x/%08x\n", entry, index, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
        return 1;
    }
    const std::string_view name(entry);
    if (!has_typed_entry(name)) return 0;
    if (!prepare(direct, true)) return 2;
    setup(direct);
    if (!invoke_typed_entry(direct, name)) return 1;
    if (finish_turn) {
        const auto fighter = direct.cpu.r[A13];
        const auto animation = fighter + P::ANIMODE;
        wr_word(&direct.cpu, animation, rd_word(&direct.cpu, animation) | (1u << eq::anim::MODE_END_BIT));
        if (!apply_wait_animation(&direct.cpu, fighter, FighterAnimationExit::leave_ring)) return 1;
    }
    auto preserved = (1u << SP) | (1u << A13);
    if (name.substr(0, 9) == "ck_climb_" && !finish_turn) preserved |= 1u << A7;
    if (name == "climb_turnbuckle" && !a.cpu.c) preserved |= (1u << A3) | (1u << A4);
    const uint32_t flags = name == "climb_turnbuckle" ? 0x40000000u : 0;
    if (!machine_comparison::same(a, direct, 256, ~preserved, flags)) {
        std::fprintf(stderr, "%s case %d differs through the explicit entry\n", entry, index);
        return 1;
    }
    return 0;
}

enum class Edge { top, bottom, left, right };
enum class Case { button, held, short_hold, repeated, wait_turn, turn, attached, running, overhead, alone, busy_slot,
                  uninterruptible, limit, past_limit, negative_limit, past_negative, subpixel, wrong_stick, gap,
                  zombie_roll, already_rolling, callback };
void configure(machine::Machine &m, Edge edge, Case test, unsigned character)
{
    auto *c = &m.cpu;
    const auto p = c->r[A13], opp = p + eq::mproc::SPRCSIZ, table = m.symbol("process_ptrs");
    const bool side = edge == Edge::left || edge == Edge::right;
    const auto face = edge == Edge::right ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
    const auto limit = side ? 0x48 : (edge == Edge::top ? 0xc0 : 0x10d);
    int delta = 0;
    if (test == Case::limit || test == Case::past_limit) delta = limit + (test == Case::past_limit);
    if (test == Case::negative_limit || test == Case::past_negative) delta = -limit - (test == Case::past_negative);
    for (unsigned i = 0; i < G::NUM_WRES; ++i) wr_long(c, table + 32*i, 0);
    if (test != Case::alone) wr_long(c, table, opp);
    wr_word(c, table + 32 + P::CLIMBING_THRU, test == Case::busy_slot);
    wr_word(c, opp + P::PLYRMODE, P::MODE_NORMAL);
    wr_word(c, opp + P::PLYR_SIDE, 1);
    wr_word(c, opp + P::INRING, 1);
    wr_word(c, p + P::PLYR_SIDE, 0);
    wr_word(c, p + P::PLYRMODE, test == Case::attached ? P::MODE_ATTACHED : test == Case::running ? P::MODE_RUNNING :
            test == Case::overhead ? P::MODE_OPPOVERHEAD : test == Case::wait_turn ? P::MODE_WAITANIM : P::MODE_NORMAL);
    wr_word(c, p + P::WRESTLERNUM, character);
    wr_word(c, p + P::STATUS_FLAGS, (test == Case::zombie_roll || test == Case::already_rolling) ? 1u << P::B_ZOMBIE : 0);
    wr_long(c, p + P::ANIBASE, test == Case::already_rolling ? rd_long(c, m.symbol("rollthru_top_anims") + 32*character) : 0);
    wr_word(c, p + P::ANIMODE, test == Case::uninterruptible ? 1u << eq::anim::MODE_UNINT_BIT : 0);
    wr_word(c, p + P::CLIMBING_THRU, 0);
    wr_word(c, p + P::FACING_DIR, test == Case::turn ? G::MOVE_UP : face);
    wr_word(c, p + P::BUT_VAL_CUR, test == Case::short_hold || test == Case::held || test == Case::repeated || test == Case::wait_turn ? 0 : 1);
    wr_word(c, m.symbol("PCNT"), 100);
    wr_word(c, p + P::CLIMB_START, test == Case::short_hold ? 80 : 79);
    wr_word(c, p + P::CLIMB_LAST, test == Case::repeated ? 100 :
            test == Case::short_hold || test == Case::held || test == Case::wait_turn ? 99 : 90);
    c->r[A4] = character % 3 == 0 ? 0 : (character % 3 == 1 ? 0x80000000u : 42);
    wr_word(c, p + P::ANI_SPEED, 256);
    const auto z = side ? R::RING_Z_CENTER + delta : edge == Edge::top ? R::RING_TOP : R::RING_BOT;
    wr_long(c, p + P::OBJ_ZPOS, (z << 16) + (test == Case::subpixel));
    wr_word(c, p + P::OBJ_XPOSINT, R::RING_X_CENTER + (side ? (edge == Edge::left ? -250 : 250) : delta));
    if (side) {
        const bool right = edge == Edge::right;
        const auto line = m.symbol(right ? "vln_right_rope" : "vln_left_rope");
        const auto x = rd_word(c, line + 0x40 + 16 * (z - rd_word(c, line + 0x10)));
        wr_word(c, p + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1), x + (test == Case::gap ? (right ? -1 : 1) : 0));
        wr_word(c, p + P::STICK_VAL_CUR, (right != (test == Case::wrong_stick)) ? G::MOVE_RIGHT : G::MOVE_LEFT);
    }
}
} // namespace

int check_exits()
{
    machine::Machine a, b, direct;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error) || !direct.init("../../xlat", error)) return 2;
    int index = 0;
    for (unsigned age : {0u, 1u, 2u}) for (unsigned duration : {20u, 21u, 22u})
        for (unsigned tick : {100u, 0u, 0x8000u}) {
            int result = compare(a, b, direct, "idiot_check", ++index, [&](auto &m){
                auto *c = &m.cpu;
                wr_word(c, m.symbol("PCNT"), tick);
                wr_word(c, c->r[A13] + P::CLIMB_START, tick - duration);
                wr_word(c, c->r[A13] + P::CLIMB_LAST, tick - age);
            });
            if (result) return result;
        }
    for (unsigned slot = 0; slot <= G::NUM_WRES; ++slot) {
        int result = compare(a, b, direct, "any_opp_outside", ++index, [&](auto &m){
            auto *c = &m.cpu;
            const auto table = m.symbol("process_ptrs"), p = c->r[A13];
            wr_word(c, p + P::PLYR_SIDE, 0);
            for (unsigned i = 0; i < G::NUM_WRES; ++i) {
                const auto opp = p + (i + 1)*eq::mproc::SPRCSIZ;
                wr_long(c, table + 32*i, i == slot || i%4 ? opp : 0);
                wr_word(c, opp + P::PLYR_SIDE, i == slot || i%4 != 1);
                wr_word(c, opp + P::INRING, i == slot || i%4 != 3);
                wr_word(c, opp + P::PLYRMODE, i != slot && i%4 == 2 ? P::MODE_DEAD : P::MODE_NORMAL);
            }
        });
        if (result) return result;
    }
    for (Edge edge : {Edge::top, Edge::bottom, Edge::left, Edge::right}) {
        const bool side = edge == Edge::left || edge == Edge::right;
        const char *entry = side ? "ck_climb_out_side" : edge == Edge::top ? "ck_climb_out_top" : "ck_climb_out_bot";
        for (Case test : {Case::button, Case::held, Case::short_hold, Case::repeated, Case::wait_turn, Case::turn,
                 Case::attached, Case::running, Case::overhead, Case::alone, Case::busy_slot, Case::uninterruptible,
                 Case::limit, Case::past_limit, Case::negative_limit, Case::past_negative, Case::subpixel,
                 Case::wrong_stick, Case::gap, Case::zombie_roll, Case::already_rolling, Case::callback}) {
            if ((test == Case::zombie_roll || test == Case::already_rolling) && edge != Edge::top) continue;
            if ((test == Case::wait_turn || test == Case::turn || test == Case::busy_slot || test == Case::wrong_stick ||
                 test == Case::gap || test == Case::callback) && !side) continue;
            if (test == Case::subpixel && side) continue;
            for (unsigned character : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u}) {
                if (character && test != Case::button && test != Case::zombie_roll && test != Case::turn) continue;
                int result = compare(a, b, direct, test == Case::callback ? "__blk204#climb" : entry, ++index,
                                     [&](auto &m){ configure(m, edge, test, character); }, test == Case::turn && character != 0);
                if (result) return result;
            }
        }
    }
    for (Edge edge : {Edge::top, Edge::bottom, Edge::left, Edge::right}) {
        const bool side = edge == Edge::left || edge == Edge::right, top = edge == Edge::top;
        const char *name = side ? "ck_climb_in_side" : top ? "ck_climb_in_top" : "ck_climb_in_bot";
        for (unsigned variant = 0; variant < 18; ++variant) {
            int result = compare(a,b, direct,name,++index,[&](auto &m) {
                configure(m, edge, Case::button, 0);
                auto *c = &m.cpu;
                const auto p = c->r[A13];
                const uint32_t modes[] = {P::MODE_RUNNING,P::MODE_ATTACHED,P::MODE_DEAD,P::MODE_HEADHELD,
                                          P::MODE_INAIR,P::MODE_INAIR2,P::MODE_OPPOVERHEAD};
                wr_word(c,p+P::PLYRMODE,variant<7 ? modes[variant] : P::MODE_NORMAL);
                wr_word(c,p+P::ANIMODE,variant==7 ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                wr_word(c,p+P::CLIMBING_THRU,variant==8);
                const auto z = side ? R::RING_Z_CENTER + (variant==9 ? 217 : 0) : (top ? R::MAT_TOP-5 : R::MAT_BOT+5);
                wr_long(c,p+P::OBJ_ZPOS,(z<<16)+(variant==10));
                const bool left = edge==Edge::left;
                if (side) {
                    const auto line=m.symbol(left ? "vln_left_matedge2" : "vln_right_matedge2");
                    const auto x=rd_word(c,line+64+16*(z-rd_word(c,line+16)));
                    wr_word(c,p+(left ? P::OBJ_COLLX2 : P::OBJ_COLLX1),x+(variant==11 ? 11 : 10));
                }
                wr_word(c,p+P::MOVE_DIR,variant==12 ? 0 : side ? (left ? G::MOVE_RIGHT : G::MOVE_LEFT) :
                        (top ? G::MOVE_DOWN : G::MOVE_UP));
                wr_word(c,p+P::BUT_VAL_CUR,variant==13 || variant==14 ? 0 : 1);
                wr_word(c,p+P::CLIMB_LAST, variant==14 ? 99 : 90);
                wr_word(c,p+P::FACING_DIR,variant==15 ? G::MOVE_UP : (left ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT));
            });
            if (result) return result;
        }
    }
    for (const char *name : {"set_tbukl_confine","__blk209#jump_in","set_tbukl_airmode","setup_freetoss",
            "target_whoihit","hit_nearest","set_raisearm_bit","drone_change_back","__blk373#ok2","__blk373#x_flip",
            "__blk373#dorun_flung"}) {
        for (unsigned v=0; v<12; ++v) {
            int result=compare(a,b, direct,name,++index,[&](auto &m){
                configure(m,Edge::top,Case::button,0);
                auto *c=&m.cpu;
                const auto p=c->r[A13], opp=p+eq::mproc::SPRCSIZ;
                wr_word(c,p+P::WRESTLERNUM,v==1 ? 3 : 0);
                wr_word(c,p+P::CLOSEST_NUM,0);
                wr_long(c,p+P::WHOIHIT,opp);
                wr_long(c,p+P::OBJ_XVEL,0xfffe0003);
                wr_word(c,p+P::PLYRNUM,v%4);
                wr_word(c,p+P::PLYRMODE,v&1 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(c,opp+P::PLYRMODE,v&2 ? P::MODE_DEAD : P::MODE_NORMAL);
                wr_word(c,opp+P::INRING,v&1);
                wr_word(c,p+P::INRING,v%3);
                wr_word(c,p+P::OBJ_XPOSINT,R::RING_X_CENTER+(v&4 ? 500 : -500));
                wr_word(c,p+P::OBJ_ZPOSINT,R::RING_TOP-20);
                wr_long(c,p+P::STATUS_FLAGS,0xf00f8000);
            });
            if (result) return result;
        }
    }
    for (bool right : {false, true}) for (unsigned variant=0; variant<8; ++variant)
        for (unsigned character : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u}) {
            const bool expected = variant <= 1 || variant == 4;
            const auto result = compare(a, b, direct, "climb_turnbuckle", ++index, [&](auto &m) {
                configure(m, right ? Edge::right : Edge::left, Case::button, character);
                auto *c = &m.cpu;
                const auto fighter = c->r[A13], other = fighter + eq::mproc::SPRCSIZ;
                const auto line = m.symbol(right ? "vln_right_rope" : "vln_left_rope");
                const auto z = R::RING_TOP + (variant == 6 ? 6 : 5);
                const auto edge_x = rd_word(c, line + 64 + 16 * (z - rd_word(c, line + 16)));
                const auto distance = variant == 5 ? 6 : 5;
                wr_word(c, fighter + P::OBJ_ZPOSINT, z);
                wr_word(c, fighter + P::INRING, variant == 2);
                wr_word(c, fighter + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1),
                        edge_x + (right ? -distance : distance));
                wr_word(c, other + P::PLYRMODE, variant == 3 || variant == 4 ? P::MODE_ONTURNBKL : P::MODE_NORMAL);
                wr_word(c, other + P::OBJ_XPOSINT, R::RING_X_CENTER + ((right != (variant == 4)) ? 100 : -100));
                const auto stick = right ? G::MOVE_UP_RIGHT : G::MOVE_UP_LEFT;
                const auto mask = G::MOVE_UP | G::MOVE_DOWN | G::MOVE_LEFT | G::MOVE_RIGHT;
                const auto flips = rd_word(c, m.symbol("__blk185#face_turnbuckle") + 16 * character);
                wr_word(c, fighter + P::FACING_DIR, variant == 1 ? (flips ? stick ^ mask : stick) : G::MOVE_DOWN);
                c->r[A0] = variant == 7 ? G::MOVE_UP : stick;
            });
            if (result) return result;
            if (bool(a.cpu.c) != expected) {
                std::fprintf(stderr, "Unexpected corner availability: right %d variant %u wrestler %u\n",
                             right, variant, character);
                return 2;
            }
        }
    std::printf("%d original/native comparisons, including both turnbuckles and explicit rope transitions\n", index);
    return 0;
}
