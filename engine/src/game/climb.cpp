// Climbing a turnbuckle (WRESTLE2.ASM climb_turnbuckle), rewritten in C++.
//
// a0 = the stick. Pushing up-left / up-right into a top corner at the ropes (in the ring, nobody on or climbing a
// turnbuckle on that side) starts the climb - carry set: put in the corner, facing the turnbuckle or away from it
// (#face_turnbuckle, per wrestler); if he must turn first, the turn's animation and mode WAITANIM, with #climb as
// the code to run when it ends (CODE_ADDR); else #climb now: the climbing animation, mode CLIMBTURNBKL.
// Otherwise carry clear. Registers and flags as the original's.
#include <string>
#include <tuple>

#include "game/game.h"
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
    if (rd_word(c, c->r[A13] + P::PLYRMODE) != P::MODE_DEAD) wr_word(c, c->r[A13] + P::PLYRMODE, m);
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

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

bool register_climb(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    A = {s("process_ptrs"), s("__blk185#face_turnbuckle"), s("__blk185#climb_anims"), s("__blk185#climb")};
    const uint32_t entry_addr = s("climb_turnbuckle");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry_addr, 1, entry<climb_turnbuckle>, "climb_turnbuckle (C++)") ||
        !gsp_native_register(A.climb, 1, entry<climb_start>, "climb_turnbuckle #climb (C++)")) {
        error = "cannot register climb_turnbuckle (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
