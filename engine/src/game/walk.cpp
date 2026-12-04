// Walking and running into the ropes (WRESTLE.ASM execute_walk and its helpers, bounce_off_ropes), rewritten in C++.
//
// execute_walk: a step sound every 32 ticks while walking, nothing while turning (INTURN: a stick at rest clears
// the velocities), else the MOVE_DIR's walk handler - flip the image to the side walked, the direction (down-left /
// down-right with down blocked: sideways), set_velocities (the wrestler's walk speed table: slower backing up, faster
// by a downed opponent or walking fast) and change_walk_anim (the torso and leg animations by facing and direction);
// a stick at rest: stand (set_rotate_anim). bounce_off_ropes: a runner in the ring whose box reaches the rope ahead
// (closer by his bounce_xoffsets) bounces off it.
//
// The registers and flags are the original's: set_velocities reads a3 / a4 its caller left when the opponent is down
// (the original does not load them on that path).
#include <string>
#include <tuple>

#include "game/game.h"
#include "game/mat_sounds.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace D = eq::display;

constexpr uint32_t kMult = 256 * 90 / 100, kGrndMult = 256 * 150 / 100;  // MULT, GRND_MULT

struct Addr {
    uint32_t pcnt, convert_table, torso_anims, leg_anims, rotate_anims, velocity_tables, walk_table, zip,
        bounce_xoffsets, bounce_anims, vln_left_rope, vln_right_rope;
} A;

using native::Probe;
using native::hit;
Probe p_walk("walk (C++): execute_walk"), p_sound("walk (C++): step sound"), p_turn("walk (C++): turning"),
    p_turn_rest("walk (C++): turning, stick at rest: stop"), p_stand("walk (C++): stick at rest: stand"),
    p_step("walk (C++): a walk handler"), p_blocked("walk (C++): down blocked: sideways"),
    p_other("walk (C++): other table entry (original)"), p_sv_back("walk (C++): set_velocities: backing up"),
    p_sv_gnd("walk (C++): set_velocities: opponent down / walking fast"),
    p_sv_back_z("walk (C++): set_velocities: backing up or down"), p_risk("walk (C++): change_walk_anim: risk cleared"),
    p_fast("walk (C++): change_walk_anim: fast legs"), p_unint("walk (C++): change_walk_anim: torso uninterruptible"),
    p_bounce("walk (C++): bounce_off_ropes: bounce"), p_bounce_risk("walk (C++): bounce_off_ropes: high risk armed"),
    p_bounce_left("walk (C++): bounce_off_ropes: running left");

uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = gsp_ld(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}
uint32_t my(gsp_t *c, uint32_t f) { return load(c, c->r[A13] + f); }
void set_my(gsp_t *c, uint32_t f, uint32_t v) { gsp_st(c, c->r[A13] + f, 0, v); }
void set_my_long(gsp_t *c, uint32_t f, uint32_t v) { gsp_st(c, c->r[A13] + f, 1, v); }

// (callr: one level deeper)
template <void (*F)(gsp_t *)>
void callr(gsp_t *c)
{
    const Frame f(c);
    F(c);
}
// CALLA change_anim1 / change_anim2 (A0: the script).
bool anim(gsp_t *c, bool (*change)(gsp_t *))
{
    const Frame f(c);
    return change(c);
}
bool le(const gsp_t *c) { return (c->n ^ c->v) || c->z; }

// a0 = a direction's bits -> a0 = 0-7 (#convert_table).
void convert_facing_(gsp_t *c) { c->r[A0] = load(c, gsp_add(c, gsp_sll(c, c->r[A0], 4), A.convert_table, 0)); }

// a0 = the wrestler's table entry for (from, to) facing, both by their diagonal (0-3): the table of `table` by
// WRESTLERNUM, entry (from * 4 + to).
void facing_pair(gsp_t *c, uint32_t table)
{
    uint32_t *r = c->r;
    r[A0] = my(c, P::FACING_DIR);
    callr<convert_facing_>(c);
    r[A1] = gsp_sll(c, gsp_srl(c, r[A0], 1), 2);
    r[A0] = my(c, P::NEW_FACING_DIR);
    callr<convert_facing_>(c);
    r[A0] = gsp_sll(c, gsp_add(c, gsp_srl(c, r[A0], 1), r[A1], 0), 5);
    r[A14] = load(c, gsp_add(c, gsp_sll(c, my(c, P::WRESTLERNUM), 5), table, 0), 1);
    r[A0] = gsp_add(c, r[A0], r[A14], 0);
}

}  // namespace

void convert_facing(gsp_t *c) { convert_facing_(c); }

// a0 = the stand / rotate animation by FACING_DIR and NEW_FACING_DIR; FACING_DIR = NEW_FACING_DIR.
void set_rotate_anim(gsp_t *c)
{
    facing_pair(c, A.rotate_anims);
    set_my(c, P::FACING_DIR, c->r[A14] = my(c, P::NEW_FACING_DIR));
    c->r[A0] = load(c, c->r[A0], 1);
}

uint32_t rotate_fighter_toward(gsp_t *c, uint32_t fighter, uint32_t direction)
{
    const auto facing = rd_word(c, fighter + P::FACING_DIR);
    const auto from = rd_word(c, A.convert_table + 16 * facing) >> 1;
    const auto to = rd_word(c, A.convert_table + 16 * direction) >> 1;
    const auto table = rd_long(c, A.rotate_anims + 32 * rd_word(c, fighter + P::WRESTLERNUM));
    wr_word(c, fighter + P::NEW_FACING_DIR, direction);
    wr_word(c, fighter + P::FACING_DIR, direction);
    return rd_long(c, table + 32 * (from * 4 + to));
}

// OBJ_XVEL, OBJ_ZVEL from the wrestler's walk table by MOVE_DIR: 10% slower backing away from his facing, 50% faster
// with the opponent down (or dead) or walking fast.
void set_velocities(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A0] = my(c, P::MOVE_DIR);
    callr<convert_facing_>(c);
    r[A0] = gsp_sll(c, r[A0], 6);
    r[A2] = load(c, gsp_add(c, gsp_sll(c, my(c, P::WRESTLERNUM), 5), A.velocity_tables, 0), 1);
    r[A2] = gsp_add(c, r[A2], r[A0], 0);
    r[A1] = load(c, r[A2], 1);
    r[A2] += 32;
    bool fast = (r[A0] = my(c, P::WALK_FAST)) != 0;
    if (!fast) {
        callr<get_opp_process>(c);
        r[A0] = load(c, r[A0] + P::PLYRMODE);
        gsp_sub(c, r[A0], P::MODE_ONGROUND, 0);
        fast = c->z;
        if (!fast) {
            gsp_sub(c, r[A0], P::MODE_DEAD, 0);
            fast = c->z;
        }
    }
    auto slower = [&](uint32_t mult) {
        r[A0] = mult;
        r[A1] *= gsp_sext(r[A0], c->fs[1]);
        r[A1] = gsp_sra(c, r[A1], 8);
    };
    if (fast) {
        hit(p_sv_gnd);
        slower(kGrndMult);
    } else {
        r[A3] = my(c, P::MOVE_DIR);
        r[A4] = my(c, P::FACING_DIR);
        r[A14] = (r[A3] | r[A4]) & (G::MOVE_LEFT | G::MOVE_RIGHT);
        gsp_sub(c, r[A14], G::MOVE_LEFT | G::MOVE_RIGHT, 0);
        if (c->z) {
            hit(p_sv_back);
            slower(kMult);
        }
    }
    set_my_long(c, P::OBJ_XVEL, r[A1]);
    r[A1] = load(c, r[A2], 1);
    r[A14] = (r[A3] | r[A4]) & (G::MOVE_UP | G::MOVE_DOWN);
    gsp_sub(c, r[A14], G::MOVE_UP | G::MOVE_DOWN, 0);
    if (c->z) {
        hit(p_sv_back_z);
        slower(kMult);
    }
    set_my_long(c, P::OBJ_ZVEL, r[A1]);
}

// The walk animations: the torso by facing (unless uninterruptible), the legs by direction and facing; faster legs
// walking fast or by a downed opponent. A walk ends a combo (CONSECUTIVE_HITS) and an untaunted high-risk move.
bool change_walk_anim(gsp_t *c)
{
    uint32_t *r = c->r;
    set_my(c, P::CONSECUTIVE_HITS, r[A0] = 0);
    if (!(((r[A14] = my(c, P::RISK)) >> 15) & 1)) {
        hit(p_risk);
        set_my(c, P::RISK, r[A0] = 0);
    }
    bool fast = (r[A0] = my(c, P::WALK_FAST)) != 0;
    if (!fast) {
        callr<get_opp_process>(c);
        gsp_sub(c, r[A0] = load(c, r[A0] + P::PLYRMODE), P::MODE_ONGROUND, 0);
        fast = c->z;
    }
    if (fast) hit(p_fast);
    set_my(c, P::ANI_SPEED, r[A0] = fast ? 0xCD : 0x100);
    if (!(((r[A0] = my(c, P::ANIMODE2)) >> N::MODE_UNINT_BIT) & 1)) {
        facing_pair(c, A.torso_anims);
        r[A0] = load(c, r[A0], 1);
        if (!anim(c, change_anim2)) return false;
    } else {
        hit(p_unint);
    }
    r[A0] = my(c, P::MOVE_DIR);
    callr<convert_facing_>(c);
    r[A1] = gsp_sll(c, r[A0], 3);
    r[A0] = my(c, P::FACING_DIR);
    callr<convert_facing_>(c);
    r[A0] = gsp_sll(c, gsp_add(c, r[A0], r[A1], 0), 5);
    r[A14] = load(c, gsp_add(c, gsp_sll(c, my(c, P::WRESTLERNUM), 5), A.leg_anims, 0), 1);
    r[A0] = load(c, gsp_add(c, r[A0], r[A14], 0), 1);
    return anim(c, change_anim1);
}

namespace {

// A walk handler of execute_walk's table (#up ... #up_left): flip (0 none, 1 face right, 2 face left), `blocked`:
// down blocked (CAN_MOVE_DIR) -> walk that way instead.
struct Walk {
    int index;  // MOVE_DIR
    int flip;
    int blocked;
};
constexpr Walk kWalks[] = {{1, 0, 0}, {2, 0, 0}, {4, 2, 0}, {5, 2, 0}, {6, 2, 4}, {8, 1, 0}, {9, 1, 0}, {10, 1, 8}};

bool walk_handler(gsp_t *c, int dir)
{
    uint32_t *r = c->r;
    hit(p_step);
    for (;;) {
        const Walk *w = nullptr;
        for (const Walk &x : kWalks)
            if (x.index == dir) w = &x;
        if (w->flip) {
            r[A0] = my(c, P::OBJ_CONTROL);
            if (w->flip == 1)
                r[A0] &= ~D::M_FLIPH;
            else
                r[A0] |= D::M_FLIPH;
            c->z = r[A0] == 0;
            set_my(c, P::OBJ_CONTROL, r[A0]);
        }
        if (w->blocked) {
            c->z = !(((r[A0] = my(c, P::CAN_MOVE_DIR)) >> G::MOVE_DOWN_BIT) & 1);
            if (!c->z) {  // jrnz #left / #right
                hit(p_blocked);
                dir = w->blocked;
                continue;
            }
        }
        break;
    }
    set_my(c, P::MOVE_DIR, r[A0] = static_cast<uint32_t>(dir));
    callr<set_velocities>(c);
    const Frame f(c);
    return change_walk_anim(c);
}

}  // namespace

bool execute_walk(gsp_t *c)
{
    uint32_t *r = c->r;
    hit(p_walk);
    if ((r[A0] = my(c, P::MOVE_DIR)) != 0) {
        r[A0] = load(c, A.pcnt) & 31;
        c->z = r[A0] == 0;
        if (c->z) {
            hit(p_sound);
            if (!call_mat_sound(c, MatSound::walk)) return false;
        }
    }
    c->z = !(((r[A14] = my(c, P::ANIMODE)) >> N::MODE_INTURN_BIT) & 1);
    if (c->z) c->z = !(((r[A14] = my(c, P::ANIMODE2)) >> N::MODE_INTURN_BIT) & 1);
    if (!c->z) {
        hit(p_turn);
        if ((r[A0] = my(c, P::MOVE_DIR)) != 0) return true;
        hit(p_turn_rest);
        set_my_long(c, P::OBJ_XVEL, r[A0]);
        set_my_long(c, P::OBJ_ZVEL, r[A0]);
        return true;
    }
    set_my(c, P::ATTACK_TYPE, r[A0] = 0);
    const uint32_t dir = my(c, P::MOVE_DIR);
    r[A0] = load(c, gsp_add(c, gsp_sll(c, dir, 5), A.walk_table, 0), 1);
    const Frame f(c);  // call a0
    if (r[A0] == A.zip) {  // #zip / #do_stance
        hit(p_stand);
        set_my(c, P::MOVE_DIR, r[A0] = 0);
        c->z = 1;
        set_my_long(c, P::OBJ_XVEL, 0);
        set_my_long(c, P::OBJ_ZVEL, 0);
        callr<set_rotate_anim>(c);
        return anim(c, change_anim1);
    }
    for (const Walk &w : kWalks)
        if (static_cast<uint32_t>(w.index) == dir) return walk_handler(c, w.index);
    hit(p_other);
    return call(c, r[A0], {}, 0);
}

// A runner in the ring whose box reaches the rope ahead (closer by his bounce_xoffsets) bounces off it: the first
// bounce of one in control arms a high-risk move (RISK = 60); the bounce animation, mode BOUNCING.
bool bounce_off_ropes(gsp_t *c)
{
    uint32_t *r = c->r;
    if ((r[A0] = my(c, P::INRING)) != 0) return true;
    r[A14] = load(c, gsp_add(c, gsp_sll(c, my(c, P::WRESTLERNUM), 4), A.bounce_xoffsets, 0));
    if (!(((r[A0] = my(c, P::MOVE_DIR)) >> G::PLAYER_RIGHT_BIT) & 1)) {
        hit(p_bounce_left);
        r[A6] = A.vln_left_rope;
        callr<calc_line_x>(c);
        r[A0] = gsp_sub(c, r[A0], r[A14], 0);
        gsp_sub(c, r[A1] = my(c, P::OBJ_COLLX1), r[A0], 0);
        if (!le(c)) return true;
    } else {
        r[A6] = A.vln_right_rope;
        callr<calc_line_x>(c);
        r[A0] = gsp_add(c, r[A0], r[A14], 0);
        gsp_sub(c, r[A1] = my(c, P::OBJ_COLLX2), r[A0], 0);
        if (le(c)) return true;
    }
    hit(p_bounce);
    if ((r[A0] = my(c, P::GETUP_TIME)) == 0 && (r[A0] = my(c, P::RISK)) == 0) {
        hit(p_bounce_risk);
        set_my(c, P::RISK, r[A0] = 60);
    }
    r[A0] = load(c, gsp_add(c, gsp_sll(c, my(c, P::WRESTLERNUM), 5), A.bounce_anims, 0), 1);
    if (!anim(c, change_anim1a)) return false;
    if (rd_word(c, r[A13] + P::PLYRMODE) != P::MODE_DEAD) set_my(c, P::PLYRMODE, P::MODE_BOUNCING);  // SETMODE
    GSP_NZ(c, r[A0]);  // (PULL a0)
    c->v = 0;
    return true;
}

namespace {

template <void (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}
template <bool (*F)(gsp_t *)>
int entry_b(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

void bind_walk(const Symbols &s)
{
    bind_mat_sounds(s);
    A = {s("PCNT"), s("__blk548#convert_table"), s("__blk573#wres_torso_anims"),
         s("__blk573#wres_leg_anims"), s("__blk581#wres_rotate_anims"), s("__blk594#wres_velocity_tables"),
         s("__blk591#walk_table"), s("__blk591#zip"), s("__blk586#bounce_xoffsets"), s("__blk586#bounce_anims"),
         s("vln_left_rope"), s("vln_right_rope")};
}

bool register_walk(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_walk(s);
    if (!error.empty()) return false;
    const std::tuple<const char *, gsp_native_fn> regs[] = {
        {"convert_facing", entry<convert_facing>},     {"set_rotate_anim", entry<set_rotate_anim>},
        {"set_velocities", entry<set_velocities>},     {"change_walk_anim", entry_b<change_walk_anim>},
        {"execute_walk", entry_b<execute_walk>},       {"bounce_off_ropes", entry_b<bounce_off_ropes>},
    };
    for (const auto &[name, fn] : regs) {
        const uint32_t addr = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name + " (C++)";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::game
