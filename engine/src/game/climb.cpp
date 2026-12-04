// WRESTLE2.ASM: climb onto a turnbuckle or out through the ropes.
//
// a0 = the stick. Pushing up-left / up-right into a top corner at the ropes (in the ring, nobody on or climbing a
// turnbuckle on that side) starts the climb - carry set: put in the corner, facing the turnbuckle or away from it
// (#face_turnbuckle, per wrestler); if he must turn first, the turn's animation and mode WAITANIM, with #climb as
// the code to run when it ends (CODE_ADDR); else #climb now: the climbing animation, mode CLIMBTURNBKL.
// Otherwise carry clear. Registers and flags as the original's.
#include <string>
#include <tuple>

#include "game/climb.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace R = eq::ring;

struct Addr {
    uint32_t process_ptrs, face_turnbuckle, climb_anims, climb;
} A;

using native::Probe;
using native::hit;
Probe p_corner("climb (C++): up into a top corner"), p_taken("climb (C++): that side is taken"),
    p_climbs("climb (C++): climbs"), p_turn("climb (C++): turns first"), p_climb("climb (C++): #climb");

uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = gsp_ld(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}
bool gt(const gsp_t *c) { return !(c->n ^ c->v) && !c->z; }
bool lt(const gsp_t *c) { return c->n ^ c->v; }

// SETMODE m (a0 kept; the flags of its PULL).
void setmode(gsp_t *c, uint32_t m)
{
    if (gsp_sub(c, rd_word(c, c->r[A13] + P::PLYRMODE), P::MODE_DEAD, 0)) wr_word(c, c->r[A13] + P::PLYRMODE, m);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
}

bool anim1a(gsp_t *c)
{
    const Frame f(c);
    return change_anim1a(c);
}

}  // namespace

// #climb: the climbing animation, mode CLIMBTURNBKL, carry set.
bool climb_start(gsp_t *c)
{
    hit(p_climb);
    c->r[A0] = load(c, gsp_add(c, gsp_sll(c, load(c, c->r[A13] + P::WRESTLERNUM), 5), A.climb_anims, 0), 1);
    if (!anim1a(c)) return false;
    setmode(c, P::MODE_CLIMBTURNBKL);
    c->c = 1;
    return true;
}

bool climb_turnbuckle(gsp_t *c)
{
    uint32_t *r = c->r;
    auto no = [&] {
        c->c = 0;
        return true;
    };
    r[A4] = r[A0];
    GSP_NZ(c, r[A4]);
    if (!((r[A4] >> G::MOVE_UP_BIT) & 1)) return no();
    if ((r[A0] = load(c, r[A13] + P::INRING)) != 0) return no();
    if (gsp_sub(c, r[A0] = load(c, r[A13] + P::OBJ_ZPOSINT), R::RING_TOP + 5, 0), gt(c)) return no();
    hit(p_corner);
    gsp_sub(c, r[A0] = load(c, r[A13] + P::OBJ_XPOSINT), R::RING_X_CENTER, 0);
    const bool right = gt(c);
    {
        const Frame f(c);
        get_rope_x(c);
    }
    if (!right) {
        r[A1] = gsp_sub(c, load(c, r[A13] + P::OBJ_COLLX1), 5, 0);
        if (gsp_sub(c, r[A1], r[A0], 0), gt(c)) return no();
        r[A3] = G::MOVE_UP_LEFT;
    } else {
        r[A1] = gsp_add(c, load(c, r[A13] + P::OBJ_COLLX2), 5, 0);
        if (gsp_sub(c, r[A1], r[A0], 0), lt(c)) return no();
        r[A3] = G::MOVE_UP_RIGHT;
    }
    if (gsp_sub(c, r[A4], r[A3], 0), !c->z) return no();
    // nobody on (or climbing) a turnbuckle on his side
    r[A4] = A.process_ptrs;
    for (r[A5] = G::NUM_WRES; r[A5] != 0; r[A5]--) {
        r[A0] = load(c, r[A4], 1);
        r[A4] += 32;
        if (!r[A0]) continue;
        r[A14] = load(c, r[A0] + P::PLYRMODE);
        if (gsp_sub(c, r[A14], P::MODE_ONTURNBKL, 0), !c->z && (gsp_sub(c, r[A14], P::MODE_CLIMBTURNBKL, 0), !c->z))
            continue;
        r[A14] = load(c, r[A13] + P::OBJ_XPOSINT);
        r[A10] = load(c, r[A0] + P::OBJ_XPOSINT);
        gsp_sub(c, r[A14], R::RING_X_CENTER, 0);
        const bool me_right = gt(c);
        gsp_sub(c, r[A10], R::RING_X_CENTER, 0);
        if (me_right ? gt(c) : lt(c)) {
            hit(p_taken);
            return no();
        }
    }
    hit(p_climbs);
    wr_word(c, r[A13] + P::OBJ_ZPOSINT, r[A14] = R::RING_TOP);
    if ((r[A0] = load(c, gsp_add(c, gsp_sll(c, load(c, r[A13] + P::WRESTLERNUM), 4), A.face_turnbuckle, 0))) != 0)
        c->z = (r[A3] ^= G::MOVE_UP | G::MOVE_DOWN | G::MOVE_LEFT | G::MOVE_RIGHT) == 0;
    wr_word(c, r[A13] + P::NEW_FACING_DIR, r[A3]);
    r[A0] = load(c, r[A13] + P::FACING_DIR);
    if (gsp_sub(c, r[A3], r[A0], 0), c->z) return climb_start(c);
    hit(p_turn);
    {
        const Frame f(c);
        set_rotate_anim(c);
    }
    if (!anim1a(c)) return false;
    wr_long(c, r[A13] + P::CODE_ADDR, r[A0] = A.climb);  // run when the turn ends
    setmode(c, P::MODE_WAITANIM);
    c->c = 1;
    return true;
}

namespace {

struct { uint32_t pcnt, top, bottom, side, roll, after_turn, flung; } exits;
Probe outside("any_opp_outside: yes"), inside("any_opp_outside: no"), held("rope exit: held long enough"),
      climbed("rope exit: started"), turned("rope exit: turn first"), zombie("rope exit: zombie roll");

void find_outside_opponent(gsp_t *c)
{
    const auto saved = c->r[A3];
    c->r[A0] = A.process_ptrs;
    c->r[A1] = G::NUM_WRES;
    c->r[A2] = rd_word(c, c->r[A13] + P::PLYR_SIDE);
    bool found = false;
    do {
        const auto opponent = rd_long(c, c->r[A0]);
        c->r[A0] += 32;
        if (!opponent) continue;
        c->r[A14] = rd_word(c, opponent + P::PLYR_SIDE);
        if (c->r[A14] == c->r[A2]) continue;
        c->r[A14] = rd_word(c, opponent + P::PLYRMODE);
        if (c->r[A14] == P::MODE_DEAD) continue;
        c->r[A14] = rd_word(c, opponent + P::INRING);
        if (c->r[A14]) {
            found = true;
            break;
        }
    } while (--c->r[A1]);
    hit(found ? outside : inside);
    GSP_NZ(c, saved); // PULL A3
    c->v = 0;
    c->c = found;
}

void held_at_rope(gsp_t *c)
{
    constexpr uint32_t required_ticks = 21; // #IDIOT_COUNT
    const auto p = c->r[A13];
    c->r[A14] = rd_word(c, p + P::CLIMB_LAST);
    c->r[A0] = rd_word(c, exits.pcnt);
    if (gsp_sub(c, c->r[A14], c->r[A0], 0)) {
        ++c->r[A14];
        if (gsp_sub(c, c->r[A14], c->r[A0], 0)) {
            wr_word(c, p + P::CLIMB_START, c->r[A0]);
            wr_word(c, p + P::CLIMB_LAST, c->r[A0]);
        } else {
            wr_word(c, p + P::CLIMB_LAST, c->r[A0]);
            c->r[A14] = rd_word(c, p + P::CLIMB_START);
            c->r[A0] -= c->r[A14];
            gsp_sub(c, c->r[A0], required_ticks, 0);
            if (!lt(c)) {
                hit(held);
                c->c = 1;
                return;
            }
        }
    }
    c->c = 0;
}

uint32_t exit_script(gsp_t *c, uint32_t table)
{
    const auto character = rd_word(c, c->r[A13] + P::WRESTLERNUM);
    return c->r[A0] = load(c, gsp_add(c, table, 32 * character, 0), 1);
}

bool start_exit(gsp_t *c, ExitRope rope)
{
    hit(climbed);
    const bool side = rope == ExitRope::side;
    exit_script(c, side ? exits.side : (rope == ExitRope::top ? exits.top : exits.bottom));
    if (!anim1a(c)) return false;
    if (side) setmode(c, P::MODE_NORMAL);
    c->r[A0] = side ? 1 : 2;
    wr_word(c, c->r[A13] + P::CLIMBING_THRU, c->r[A0]);
    return true;
}

bool finish_side_exit(gsp_t *c) { return start_exit(c, ExitRope::side); }

bool face_side_rope(gsp_t *c)
{
    const auto p = c->r[A13];
    {
        Frame frame(c);
        get_rope_x(c);
    }
    const auto rope_x = c->r[A4] = c->r[A0];
    gsp_sub(c, rope_x, R::RING_X_CENTER, 0);
    const bool right = gt(c);
    c->r[A0] = load(c, p + P::STICK_VAL_CUR);
    c->z = !(c->r[A0] & (right ? G::MOVE_RIGHT : G::MOVE_LEFT));
    if (c->z) return false;
    c->r[A0] = rope_x;
    c->r[A1] = rd_word(c, p + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1));
    gsp_sub(c, c->r[A1], rope_x, 0);
    if (right ? lt(c) : gt(c)) return false;
    c->r[A2] = right ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
    return true;
}
} // namespace

namespace {
struct { uint32_t top, bottom, side, jump, left_edge, right_edge, left_rope, right_rope; } entrances;
native::Probe enter("rope entry: climb"), turn_in("rope entry: turn first"), escape("turnbuckle: outside opponent");

bool jump_in(gsp_t *c)
{
    exit_script(c, entrances.side);
    if (!anim1a(c)) return false;
    setmode(c, P::MODE_NORMAL);
    wr_word(c, c->r[A13] + P::CLIMBING_THRU, c->r[A0] = 1);
    return true;
}

bool enter_from_side(gsp_t *c, uint32_t p)
{
    const bool left = static_cast<int32_t>(rd_word(c, p + P::OBJ_XPOSINT)) < int(R::RING_X_CENTER);
    c->r[A2] = left ? G::MOVE_RIGHT_BIT : G::MOVE_LEFT_BIT;
    c->r[A6] = left ? entrances.left_edge : entrances.right_edge;
    c->r[A7] = left ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
    c->r[A14] = rd_word(c, p + (left ? P::OBJ_COLLX2 : P::OBJ_COLLX1));
    c->r[A0] = rd_word(c, p + P::PLYRMODE);
    const bool running = !gsp_sub(c, c->r[A0], P::MODE_RUNNING, 0);
    if (running) {
        if ((c->r[A0] = load(c, p + P::GETUP_TIME))) return true;
    } else {
        c->r[A0] = load(c, p + P::ANIMODE);
        c->z = !(c->r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
        if (!c->z) return true;
        c->r[A0] = rd_word(c, p + P::PLYRMODE);
        for (auto mode : {P::MODE_HEADHELD, P::MODE_HEADHOLD, P::MODE_INAIR, P::MODE_INAIR2})
            if (!gsp_sub(c, c->r[A0], mode, 0)) return true;
    }
    { Frame frame(c); calc_line_x(c); }
    const auto delta = c->r[A0] - c->r[A14];
    c->r[A0] = static_cast<int32_t>(delta) < 0 ? 0u - delta : delta;
    gsp_sub(c, c->r[A0], 10, 0);
    if (gt(c)) return true;
    c->r[A0] = load(c, p + P::MOVE_DIR);
    c->z = !(c->r[A0] & (1u << c->r[A2]));
    if (c->z) return true;
    held_at_rope(c);
    if (!c->c) {
        c->r[A0] = rd_word(c, p + P::PLYRMODE);
        if (gsp_sub(c, c->r[A0], P::MODE_RUNNING, 0) && !(c->r[A0] = load(c, p + P::BUT_VAL_CUR))) return true;
    }
    hit(enter);
    c->r[A1] = rd_word(c, p + P::FACING_DIR);
    if (!gsp_sub(c, c->r[A1], c->r[A7], 0)) return jump_in(c);
    hit(turn_in);
    wr_word(c, p + P::NEW_FACING_DIR, c->r[A7]);
    { Frame frame(c); set_rotate_anim(c); }
    if (!anim1a(c)) return false;
    wr_long(c, p + P::CODE_ADDR, c->r[A0] = entrances.jump);
    setmode(c, P::MODE_WAITANIM);
    wr_word(c, p + P::CLIMBING_THRU, c->r[A0] = 1);
    return true;
}
} // namespace

bool finish_ring_entry(gsp_t *c) { return jump_in(c); }

static bool climb_in(gsp_t *c, uint32_t p, ExitRope rope)
{
    const bool side = rope == ExitRope::side, top = rope == ExitRope::top;
    const auto mode = c->r[A14] = rd_word(c, p + P::PLYRMODE);
    for (auto blocked : {P::MODE_ATTACHED, P::MODE_DEAD})
        if (!gsp_sub(c, mode, blocked, 0)) return true;
    if (!side)
        for (auto blocked : {P::MODE_RUNNING, P::MODE_INAIR, P::MODE_INAIR2})
            if (!gsp_sub(c, mode, blocked, 0)) return true;
    if (!gsp_sub(c, mode, P::MODE_OPPOVERHEAD, 0)) return true;
    if ((c->r[A0] = load(c, p + P::CLIMBING_THRU))) return true;
    const auto delta = side ? rd_word(c, p + P::OBJ_ZPOSINT) - R::RING_Z_CENTER
                            : rd_word(c, p + P::OBJ_XPOSINT) - R::RING_X_CENTER;
    c->r[A0] = static_cast<int32_t>(delta) < 0 ? 0u - delta : delta;
    gsp_sub(c, c->r[A0], side ? 216 : (top ? 192 : 269), 0);
    if (gt(c)) return true;
    if (side) return enter_from_side(c, p);
    c->r[A0] = load(c, p + P::ANIMODE);
    c->z = !(c->r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) return true;
    c->r[A0] = rd_long(c, p + P::OBJ_ZPOS);
    if (gsp_sub(c, c->r[A0], (top ? R::MAT_TOP - 5 : R::MAT_BOT + 5) << 16, 0)) return true;
    c->r[A0] = load(c, p + P::MOVE_DIR);
    c->z = !(c->r[A0] & (top ? G::MOVE_DOWN : G::MOVE_UP));
    if (c->z) return true;
    held_at_rope(c);
    if (!c->c && !(c->r[A0] = load(c, p + P::BUT_VAL_CUR))) return true;
    hit(enter);
    exit_script(c, top ? entrances.top : entrances.bottom);
    if (!anim1a(c)) return false;
    wr_word(c, p + P::CLIMBING_THRU, c->r[A0] = 2);
    return true;
}

bool climb_in(gsp_t *c, ExitRope rope) { return climb_in(c, Process(c).base, rope); }

bool confine_turnbuckle(gsp_t *c)
{
    const auto p = c->r[A13];
    c->r[A14] = rd_word(c, p + P::WRESTLERNUM);
    if (gsp_sub(c, c->r[A14], eq::sound_h::W_YOKO, 0)) {
        c->r[A1] = rd_word(c, p + P::CLOSEST_NUM);
        { Frame frame(c); get_process_ptr(c); }
        c->r[A3] = !gsp_sub(c, rd_word(c, c->r[A0] + P::PLYRMODE), P::MODE_DEAD, 0);
        c->r[A2] = rd_word(c, p + P::PLYR_SIDE);
        c->r[A0] = A.process_ptrs;
        for (c->r[A10] = G::NUM_WRES; c->r[A10]; --c->r[A10]) {
            const auto opp = c->r[A1] = load(c, c->r[A0], 1);
            c->r[A0] += 32;
            if (!opp || !gsp_sub(c, p, opp, 0)) continue;
            c->r[A14] = rd_word(c, opp + P::PLYR_SIDE);
            if (!gsp_sub(c, c->r[A2], c->r[A14], 0)) continue;
            if (!c->r[A3]) {
                c->r[A14] = rd_word(c, opp + P::PLYRMODE);
                if (!gsp_sub(c, c->r[A14], P::MODE_DEAD, 0)) continue;
            }
            if (rd_word(c, opp + P::INRING)) {
                hit(escape);
                c->r[A14] = load(c, p + P::ANIMODE) | eq::anim::MODE_NOCONFINE;
                c->z = !c->r[A14];
                wr_word(c, p + P::ANIMODE, c->r[A14]);
                return true;
            }
        }
    }
    if (rd_word(c, p + P::INRING)) {
        wr_word(c, p + P::INRING, 0);
        wr_word(c, p + P::GROUND_Y, R::MAT_Y);
        if (static_cast<int32_t>(rd_word(c, p + P::OBJ_ZPOSINT)) < int(R::RING_TOP))
            wr_word(c, p + P::OBJ_ZPOSINT, R::RING_TOP);
        c->r[A2] = rd_word(c, p + P::OBJ_XPOSINT);
        const bool right = static_cast<int32_t>(c->r[A2]) > int(R::RING_X_CENTER);
        c->r[A6] = right ? entrances.right_rope : entrances.left_rope;
        { Frame frame(c); calc_line_x(c); }
        if (!c->z) {
            gsp_sub(c, c->r[A2], c->r[A0], 0);
            if (right ? gt(c) : lt(c)) wr_word(c, p + P::OBJ_XPOSINT, c->r[A0]);
        }
    }
    c->r[A14] = load(c, p + P::ANIMODE) & ~eq::anim::MODE_NOCONFINE;
    c->z = !c->r[A14];
    wr_word(c, p + P::ANIMODE, c->r[A14]);
    return true;
}

void bind_climb_exits(const Symbols &s)
{
    bind_process_ptrs(s);
    A.process_ptrs = s("process_ptrs");
    entrances = {s("climbin_top_anims"), s("climbin_bot_anims"), s("climbin_side_anims"), s("__blk209#jump_in"),
                 s("vln_left_matedge2"), s("vln_right_matedge2"), s("vln_left_rope"), s("vln_right_rope")};
    exits = {s("PCNT"), s("climbthru_top_anims"), s("climbthru_bot_anims"), s("climbthru_side_anims"),
             s("rollthru_top_anims"), s("__blk204#climb"), s("__blk373#dorun_flung")};
}

std::optional<bool> resume_wait_animation(gsp_t *c)
{
    const auto target = c->r[A0];
    if (target == entrances.jump) return call_cpp<finish_ring_entry>(c);
    if (target == A.climb) return call_cpp<climb_start>(c);
    if (target == exits.flung) return call_cpp<finish_flung_run>(c);
    if (target == exits.after_turn) return call_cpp<finish_side_exit>(c);
    return std::nullopt;
}

static bool climb_out(gsp_t *c, uint32_t p, ExitRope rope)
{
    if (rope == ExitRope::top && (rd_word(c, p + P::STATUS_FLAGS) & (1u << P::B_ZOMBIE))) {
        hit(zombie);
        const auto script = exit_script(c, exits.roll);
        c->r[A14] = rd_long(c, p + P::ANIBASE);
        if (!gsp_sub(c, c->r[A14], script, 0)) return true;
        if (!anim1a(c)) return false;
        wr_word(c, p + P::CLIMBING_THRU, c->r[A0] = 2);
        return true;
    }
    c->r[A14] = rd_word(c, p + P::PLYRMODE);
    for (auto mode : {P::MODE_ATTACHED, P::MODE_RUNNING, P::MODE_OPPOVERHEAD})
        if (!gsp_sub(c, c->r[A14], mode, 0)) return true;
    {
        Frame frame(c);
        find_outside_opponent(c);
    }
    if (!c->c) return true;
    const bool side = rope == ExitRope::side;
    if (side) {
        // The original addresses CLIMBING_THRU relative to the *next pointer slot* left in A0.
        c->r[A0] = rd_word(c, c->r[A0] + P::CLIMBING_THRU);
        if (!gsp_sub(c, c->r[A0], 1, 0)) return true;
    }
    const auto position = rd_word(c, p + (side ? P::OBJ_ZPOSINT : P::OBJ_XPOSINT));
    const auto delta = position - (side ? R::RING_Z_CENTER : R::RING_X_CENTER);
    c->r[A0] = static_cast<int32_t>(delta) < 0 ? 0u - delta : delta;
    gsp_sub(c, c->r[A0], side ? 0x48 : (rope == ExitRope::top ? 0xc0 : 0x10d), 0);
    if (gt(c)) return true;
    c->r[A0] = load(c, p + P::ANIMODE);
    c->z = !(c->r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) return true;
    if (side) {
        if (!face_side_rope(c)) return true;
    } else {
        c->r[A0] = rd_long(c, p + P::OBJ_ZPOS);
        const auto edge = rope == ExitRope::top ? R::RING_TOP : R::RING_BOT;
        if (gsp_sub(c, c->r[A0], edge << 16, 0)) return true;
    }
    {
        Frame frame(c);
        held_at_rope(c);
    }
    if (c->c) {
        if (side) {
            c->r[A1] = rd_word(c, p + P::PLYRMODE);
            if (!gsp_sub(c, c->r[A1], P::MODE_WAITANIM, 0)) return true;
        }
    } else if (!(c->r[A0] = load(c, p + P::BUT_VAL_CUR))) {
        return true;
    }
    if (side) {
        c->r[A1] = rd_word(c, p + P::FACING_DIR);
        if (gsp_sub(c, c->r[A1], c->r[A2], 0)) {
            hit(turned);
            wr_word(c, p + P::NEW_FACING_DIR, c->r[A2]);
            {
                Frame frame(c);
                set_rotate_anim(c);
            }
            if (!anim1a(c)) return false;
            c->r[A0] = exits.after_turn;
            wr_long(c, p + P::CODE_ADDR, c->r[A0]);
            setmode(c, P::MODE_WAITANIM);
            wr_word(c, p + P::CLIMBING_THRU, c->r[A0] = 1);
            return true;
        }
    }
    return start_exit(c, rope);
}

bool climb_out(gsp_t *c, ExitRope rope) { return climb_out(c, Process(c).base, rope); }

RopeCrossingResult try_cross_rope(gsp_t *c, uint32_t fighter, ExitRope rope,
                                 RopeCrossing crossing, uint32_t blocked_directions)
{
    const Frame frame(c);
    c->r[A7] = blocked_directions;
    const bool ok = crossing == RopeCrossing::enter ? climb_in(c, fighter, rope) : climb_out(c, fighter, rope);
    // A side entrance can replace the direction even when the climb is declined.
    return {c->r[A7], ok};
}

namespace {
template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

void bind_turnbuckle(const Symbols &s)
{
    A = {s("process_ptrs"), s("__blk185#face_turnbuckle"), s("__blk185#climb_anims"), s("__blk185#climb")};
}

bool register_climb(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_turnbuckle(s);
    bind_climb_exits(s);
    const uint32_t entry_addr = s("climb_turnbuckle");
    const std::pair<uint32_t, gsp_native_fn> added[] = {
        {s("ck_climb_in_top"), [](gsp_t *c){ return climb_in(c, ExitRope::top) ? returns(c) : 1; }},
        {s("ck_climb_in_bot"), [](gsp_t *c){ return climb_in(c, ExitRope::bottom) ? returns(c) : 1; }},
        {s("ck_climb_in_side"), [](gsp_t *c){ return climb_in(c, ExitRope::side) ? returns(c) : 1; }},
        {entrances.jump, entry<jump_in>},
        {s("set_tbukl_confine"), entry<confine_turnbuckle>},
        {s("any_opp_outside"), [](gsp_t *c){ find_outside_opponent(c); return returns(c); }},
        {s("idiot_check"), [](gsp_t *c){ held_at_rope(c); return returns(c); }},
        {s("ck_climb_out_side"), [](gsp_t *c){ return climb_out(c, ExitRope::side) ? returns(c) : 1; }},
        {s("ck_climb_out_top"), [](gsp_t *c){ return climb_out(c, ExitRope::top) ? returns(c) : 1; }},
        {s("ck_climb_out_bot"), [](gsp_t *c){ return climb_out(c, ExitRope::bottom) ? returns(c) : 1; }},
        {exits.after_turn, [](gsp_t *c){ return finish_side_exit(c) ? returns(c) : 1; }}
    };
    if (!error.empty()) return false;
    for (auto [addr, fn] : added) if (!gsp_native_register_entry(addr, fn, "WRESTLE2: climb out")) {
        error = "cannot register climb out";
        return false;
    }
    if (!gsp_native_register_entry(entry_addr, entry<climb_turnbuckle>, "climb_turnbuckle (C++)") ||
        !gsp_native_register_entry(A.climb, entry<climb_start>, "climb_turnbuckle #climb (C++)")) {
        error = "cannot register climb_turnbuckle (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
