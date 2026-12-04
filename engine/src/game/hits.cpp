// Hits (COLLIS.ASM check_collisions, object_collisions), rewritten in C++.
//
// Every tick the match's loop checks, for each wrestler whose animation is in a striking frame (MODE_CHECKHIT), its
// attack box against every other wrestler's collision box - forwards on even ticks, backwards on odd - until one
// hits (MODE_STATUS): wrestler_hit then resolves the strike. A hit doesn't count on a wrestler who can't be
// hit (no collisions, a zombie, pinned unless the attacker pins, a dead one with teammates alive or by a puppet move,
// one doing a push against anything but a flying attack, a flyer against a push), nor on the wrong one (a smart attack's
// target, a combo's victim), nor across the ropes. Before that, the special objects (thrown things: per-side lists and
// a neutral one) get their boxes and are checked against each other (special_hit) and against the wrestlers
// (wrestler_hit_special).
//
// The original works in registers - A13 replaced by the victim, A6-A8 and A10 (the calling process's locals) by its
// loops - and leaves them so: the machine's registers here (see confine.cpp).
#include <string>

#include "game/game.h"
#include "game/particles.h"
#include "game/reactions.h"
#include "game/wrestler_hit.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
namespace D = eq::display;
namespace Sp = eq::special;

struct Addr {
    uint32_t process_ptrs, round_tickcount, plyr1_objlist, plyr2_objlist, neutral_objlist, x1, x2, y1, y2, z1, z2;
    uint32_t entry;
} A;

using native::Probe;
using native::hit;
Probe hit_disabled("wres_collis_off"), run_near("good_run_hit: yes"), run_miss("good_run_hit: no"),
    yoko_down("good_run_hit: Yokozuna recovering");
Probe p_tick("hits (C++): checked"), p_odd("hits (C++): odd tick (backwards)"),
    p_attacker("hits (C++): a wrestler striking"), p_touch("hits (C++): boxes touch"),
    p_hit("hits (C++): a hit (wrestler_hit)"), p_dead_mates("hits (C++): on a dead one, teammates alive: no"),
    p_puppet("hits (C++): on a dead one by a puppet move: no"), p_pinned("hits (C++): on a pinned one: no"),
    p_push("hits (C++): on one pushing: only flying attacks"), p_waithit("hits (C++): the attacker waited for it"),
    p_blocker("hits (C++): on one blocking"), p_objects("hits (C++): special objects"),
    p_obj_obj("hits (C++): a special object hits another"), p_obj_wrestler("hits (C++): a special object hits a wrestler");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// PUSH/PULL of registers: the stack as deep as the original's meanwhile.
struct Pushed {
    gsp_t *c;
    int regs[4];
    uint32_t vals[4];
    int n;
    Pushed(gsp_t *cpu, std::initializer_list<int> rs) : c(cpu), n(0)
    {
        for (int r : rs) regs[n] = r, vals[n] = c->r[r], n++;
        c->r[SP] -= 32u * static_cast<uint32_t>(n);
    }
    ~Pushed()
    {
        c->r[SP] += 32u * static_cast<uint32_t>(n);
        for (int i = 0; i < n; i++) c->r[regs[i]] = vals[i];
    }
};

// The boxes of a list of special objects (A0: the list's head).
void set_spobj_boxes(gsp_t *c, uint32_t list)
{
    uint32_t *r = c->r;
    for (r[A0] = rd_long(c, list); r[A0] != 0; r[A0] = rd_long(c, r[A0] + Sp::SP_NEXT)) {
        const uint32_t o = r[A0];
        r[A1] = rd_word(c, o + Sp::SP_OBJ_YPOSINT) + (r[A14] = rd_word(c, o + Sp::SP_YOFF));
        wr_word(c, o + Sp::SP_COLLY1, r[A1]);
        wr_word(c, o + Sp::SP_COLLY2, r[A1] += (r[A14] = rd_word(c, o + Sp::SP_HEIGHT)));
        r[A1] = rd_word(c, o + Sp::SP_OBJ_ZPOSINT) + (r[A14] = rd_word(c, o + Sp::SP_ZOFF));
        wr_word(c, o + Sp::SP_COLLZ1, r[A1]);
        wr_word(c, o + Sp::SP_COLLZ2, r[A1] += (r[A14] = rd_word(c, o + Sp::SP_DEPTH)));
        const bool flipped = ((r[A14] = rd_word(c, o + Sp::SP_OBJCONTROL)) >> D::B_FLIPH) & 1;
        r[A1] = rd_word(c, o + Sp::SP_OBJ_XPOSINT);
        r[A14] = rd_word(c, o + Sp::SP_XOFF);
        if (flipped) {
            wr_word(c, o + Sp::SP_COLLX2, r[A1] -= r[A14]);
            wr_word(c, o + Sp::SP_COLLX1, r[A1] -= (r[A14] = rd_word(c, o + Sp::SP_WIDTH)));
        } else {
            wr_word(c, o + Sp::SP_COLLX1, r[A1] += r[A14]);
            wr_word(c, o + Sp::SP_COLLX2, r[A1] += (r[A14] = rd_word(c, o + Sp::SP_WIDTH)));
        }
    }
}

// Does box `b` (its COLL fields at x1f..z2f) touch the box in A0-A5 (x1, x2, y1, y2, z1, z2)? A14 as the original.
bool touches(gsp_t *c, uint32_t b, uint32_t x1f, uint32_t x2f, uint32_t y1f, uint32_t y2f, uint32_t z1f,
             uint32_t z2f)
{
    uint32_t *r = c->r;
    return s32(r[A14] = rd_word(c, b + x2f)) >= s32(r[A0]) && s32(r[A14] = rd_word(c, b + x1f)) <= s32(r[A1]) &&
           s32(r[A14] = rd_word(c, b + y2f)) >= s32(r[A2]) && s32(r[A14] = rd_word(c, b + y1f)) <= s32(r[A3]) &&
           s32(r[A14] = rd_word(c, b + z2f)) >= s32(r[A4]) && s32(r[A14] = rd_word(c, b + z1f)) <= s32(r[A5]);
}

// A special object's box into A0-A5.
void object_box(gsp_t *c, uint32_t o)
{
    uint32_t *r = c->r;
    r[A0] = rd_word(c, o + Sp::SP_COLLX1), r[A1] = rd_word(c, o + Sp::SP_COLLX2);
    r[A2] = rd_word(c, o + Sp::SP_COLLY1), r[A3] = rd_word(c, o + Sp::SP_COLLY2);
    r[A4] = rd_word(c, o + Sp::SP_COLLZ1), r[A5] = rd_word(c, o + Sp::SP_COLLZ2);
}

// Special objects of list A6 against those of list A7: the first touching pair, special_hit.
bool objlist2objlist(gsp_t *c)
{
    uint32_t *r = c->r;
    for (r[A6] = rd_long(c, r[A6]); r[A6] != 0; r[A6] = rd_long(c, r[A6] + Sp::SP_NEXT)) {
        r[A8] = rd_long(c, r[A7]);
        if (!r[A8]) return true;
        object_box(c, r[A6]);
        for (; r[A8] != 0; r[A8] = rd_long(c, r[A8] + Sp::SP_NEXT))
            if (touches(c, r[A8], Sp::SP_COLLX1, Sp::SP_COLLX2, Sp::SP_COLLY1, Sp::SP_COLLY2, Sp::SP_COLLZ1,
                        Sp::SP_COLLZ2)) {
                hit(p_obj_obj);
                return call_cpp<collide_projectiles>(c, {}, 1, r[A6], r[A8]);
            }
    }
    return true;
}

// Special objects of list A10 against the wrestlers (A13 each): the first hit, wrestler_hit_special.
bool objlist2player(gsp_t *c)
{
    uint32_t *r = c->r;
    const Pushed keep(c, {A13});
    for (r[A10] = rd_long(c, r[A10]); r[A10] != 0; r[A10] = rd_long(c, r[A10] + Sp::SP_NEXT)) {
        object_box(c, r[A10]);
        for (r[A7] = A.process_ptrs, r[A6] = G::NUM_WRES; r[A6] != 0; r[A6]--) {
            r[A13] = rd_long(c, r[A7]);
            r[A7] += 32;
            if (!r[A13]) continue;
            if (((r[A14] = rd_word(c, r[A13] + P::ANIMODE)) >> N::MODE_NOCOLLIS_BIT) & 1) continue;
            if (touches(c, r[A13], P::OBJ_COLLX1, P::OBJ_COLLX2, P::OBJ_COLLY1, P::OBJ_COLLY2, P::OBJ_COLLZ1,
                        P::OBJ_COLLZ2)) {
                hit(p_obj_wrestler);
                return call_cpp<react_special>(c);
            }
        }
    }
    return true;
}

bool object_collisions(gsp_t *c)
{
    uint32_t *r = c->r;
    for (uint32_t list : {A.plyr1_objlist, A.plyr2_objlist, A.neutral_objlist}) {
        const Frame f(c);
        set_spobj_boxes(c, list);
    }
    if (rd_long(c, A.plyr1_objlist) || rd_long(c, A.plyr2_objlist) || rd_long(c, A.neutral_objlist)) hit(p_objects);
    r[A6] = A.plyr1_objlist;
    r[A7] = A.plyr2_objlist;
    {
        const Frame f(c);
        if (!objlist2objlist(c)) return false;
    }
    for (uint32_t list : {A.plyr1_objlist, A.plyr2_objlist, A.neutral_objlist}) {
        r[A10] = list;
        const Frame f(c);
        if (!objlist2player(c)) return false;
    }
    return true;
}

struct AttackBox {
    uint16_t x1, x2, y1, y2, z1, z2;
};

AttackBox measure_attack_box(gsp_t *c, uint32_t attacker)
{
    const auto field = [&](uint32_t f) { return rd_word(c, attacker + f); };
    const auto y1 = field(P::OBJ_YPOSINT) + field(P::OBJ_ATTYOFF);
    const auto z1 = field(P::OBJ_ZPOSINT) + field(P::OBJ_ATTZOFF);
    const auto control = field(P::OBJ_CONTROL);
    const bool flipped = control & D::M_FLIPH;
    const auto x = field(P::OBJ_XPOSINT), offset = field(P::OBJ_ATTXOFF), width = field(P::OBJ_ATTWIDTH);
    const auto x1 = flipped ? x - offset - width : x + offset;
    const auto x2 = x1 + width;
    const AttackBox box{static_cast<uint16_t>(x1), static_cast<uint16_t>(x2),
                        static_cast<uint16_t>(y1), static_cast<uint16_t>(y1 + field(P::OBJ_ATTHEIGHT)),
                        static_cast<uint16_t>(z1), static_cast<uint16_t>(z1 + field(P::OBJ_ATTDEPTH))};
    // Preserve the original COLLIS observations for snapshots and legacy diagnostics.
    wr_word(c, A.x1, box.x1);
    wr_word(c, A.x2, box.x2);
    wr_word(c, A.y1, box.y1);
    wr_word(c, A.y2, box.y2);
    wr_word(c, A.z1, box.z1);
    wr_word(c, A.z2, box.z2);
    c->r[A0] = flipped ? x1 : x2;
    c->r[A1] = width;
    c->r[A14] = control;
    return box;
}

bool check_collis(gsp_t *c, const AttackBox &box, StrikeActors actors)
{
    uint32_t *r = c->r;
    const auto [atk, vic] = actors;
    const auto a = [&](uint32_t f) { return rd_word(c, atk + f); };
    const auto v = [&](uint32_t f) { return rd_word(c, vic + f); };
    if (((r[A0] = v(P::ANIMODE)) >> N::MODE_NOCOLLIS_BIT) & 1) return true;
    if ((r[A0] = a(P::IMMOBILIZE_TIME)) != 0) return true;  // immobilized: hits nobody
    // the attack box against the victim's
    struct Edge { uint16_t attack; uint32_t projection, target; };
    const Edge sides[] = {{box.x1, A.x1, P::OBJ_COLLX2}, {box.x2, A.x2, P::OBJ_COLLX1},
                          {box.y1, A.y1, P::OBJ_COLLY2}, {box.y2, A.y2, P::OBJ_COLLY1},
                          {box.z1, A.z1, P::OBJ_COLLZ2}, {box.z2, A.z2, P::OBJ_COLLZ1}};
    for (int i = 0; i < 6; i++) {
        const auto &edge = sides[i];
        r[A0] = c->fs[0] != 16 ? rd_word(c, edge.projection) :
            c->fe[0] ? gsp_sext(edge.attack, 16) : edge.attack;
        r[A1] = v(edge.target);
        if (i % 2 == 0 ? s32(r[A1]) < s32(r[A0]) : s32(r[A1]) > s32(r[A0])) return true;
    }
    hit(p_touch);
    if (((r[A0] = a(P::STATUS_FLAGS)) >> P::B_SMART_ATTACK) & 1)
        if ((r[A0] = rd_long(c, atk + P::SMART_TARGET)) != vic) return true;
    if ((r[A14] = a(P::COMBO_COUNT)) != 0)
        if ((r[A14] = rd_long(c, atk + P::WHOIHIT)) != vic) return true;
    if ((r[A0] = v(P::PLYRMODE)) == P::MODE_DEAD) {
        if (has_teammate(c, vic, Teammates::living)) {
            hit(p_dead_mates);
            return true;
        }
        r[A14] = a(P::ATTACK_MODE);
        if (r[A14] == P::AMODE_PUPPET || r[A14] == P::AMODE_PUPPET2) {
            hit(p_puppet);
            return true;
        }
    }
    if (((r[A14] = v(P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) return true;
    if (!(((r[A14] = a(P::STATUS_FLAGS)) >> P::B_DID_PIN) & 1) && (((r[A14] = v(P::STATUS_FLAGS)) >> P::B_PINNED) & 1)) {
        hit(p_pinned);
        return true;
    }
    r[A0] = a(P::INRING);
    if ((r[A14] = v(P::INRING)) != r[A0]) return true;  // across the ropes
    if ((r[A14] = a(P::ATTACK_MODE)) == P::AMODE_PUSH) {
        r[A14] = v(P::PLYRMODE);
        if (r[A14] == P::MODE_INAIR || r[A14] == P::MODE_INAIR2) return true;
    }
    if (((r[A14] = rd_long(c, vic + P::STATUS_FLAGS)) >> P::B_PUSH) & 1) {
        r[A14] = a(P::ATTACK_MODE);
        if (r[A14] != P::AMODE_FLYKICK && r[A14] != P::AMODE_BSTOMP && r[A14] != P::AMODE_BLBOWDROP) {
            hit(p_push);
            return true;
        }
    }
    if (((r[A14] = a(P::ANIMODE)) >> N::MODE_WAITHITOPP_BIT) & 1) {
        hit(p_waithit);
        wr_word(c, atk + P::ANIMODE, r[A14] &= ~N::MODE_WAITHITOPP);
        r[A14] = 0;
        wr_word(c, atk + P::ANICNT, 0);
        wr_word(c, atk + P::ANICNT2, 0);
    }
    r[A14] = 0;
    if ((r[A0] = v(P::PLYRMODE)) == P::MODE_BLOCK) {
        hit(p_blocker);
        r[A14] = 1;
    }
    wr_word(c, atk + P::HITBLOCKER, r[A14]);
    // the side it comes from
    r[A0] = G::MOVE_RIGHT;
    r[A1] = a(P::OBJ_XPOSINT);
    r[A2] = v(P::OBJ_XPOSINT);
    if (s32(r[A1]) <= s32(r[A2])) r[A0] = G::MOVE_LEFT;
    r[A14] = G::MOVE_DOWN;
    r[A1] = rd_long(c, atk + P::OBJ_ZPOS);
    r[A2] = rd_long(c, vic + P::OBJ_ZPOS);
    if (s32(r[A1]) <= s32(r[A2])) r[A14] = G::MOVE_UP;
    r[A0] |= r[A14];
    wr_word(c, vic + P::PLYR_HIT_SIDE, r[A0]);
    wr_word(c, atk + P::PLYR_HIT_SIDE, r[A0]);
    wr_word(c, atk + P::ANIMODE, r[A0] = a(P::ANIMODE) | N::MODE_STATUS);
    hit(p_hit);
    return call_cpp<resolve_wrestler_strike>(c, {}, 1, actors);
}

}  // namespace

// The tick's hits (see above).
bool check_collisions(gsp_t *c)
{
    uint32_t *r = c->r;
    hit(p_tick);
    {
        const Frame f(c);
        if (!object_collisions(c)) return false;
    }
    const Pushed keep(c, {A13});
    const bool odd = ((r[A0] = rd_word(c, A.round_tickcount)) & 1) != 0;
    if (odd) hit(p_odd);
    r[A0] &= 1;
    r[A4] = odd ? A.process_ptrs + 32 * G::NUM_WRES : A.process_ptrs;
    for (r[A5] = G::NUM_WRES; r[A5] != 0; r[A5]--) {
        if (odd) r[A4] -= 32;
        r[A10] = rd_long(c, r[A4]);
        if (!odd) r[A4] += 32;
        if (!r[A10]) continue;
        if (!(((r[A0] = rd_word(c, r[A10] + P::ANIMODE)) >> N::MODE_CHECKHIT_BIT) & 1)) continue;
        hit(p_attacker);
        const Pushed outer(c, {A4, A5});
        const auto box = [&] {
            const Frame f(c);
            return measure_attack_box(c, r[A10]);
        }();
        for (r[A4] = A.process_ptrs, r[A5] = G::NUM_WRES; r[A5] != 0; r[A5]--) {
            r[A13] = rd_long(c, r[A4]);
            r[A4] += 32;
            if (!r[A13] || r[A13] == r[A10]) continue;
            {
                const Pushed inner(c, {A4, A5});
                const Frame f(c);
                if (!check_collis(c, box, {r[A10], r[A13]})) return false;
            }
            if (((r[A0] = rd_word(c, r[A10] + P::ANIMODE)) >> N::MODE_STATUS_BIT) & 1) return true;  // hit someone
        }
    }
    return true;
}

namespace {
int entry(gsp_t *c)
{
    return check_collisions(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

// REACT5.ASM compares the absolute 16.16 depth difference after dropping its fractional part.
bool running_strike_reaches(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto delta = gsp_ld(c, actors.attacker + P::OBJ_ZPOS, 1) - gsp_ld(c, actors.victim + P::OBJ_ZPOS, 1);
    const auto distance = (static_cast<int32_t>(delta) < 0 ? 0u - delta : delta) >> 16;
    r[A1] = distance;
    r[A0] = rd_word(c, actors.attacker + P::WRESTLERNUM);
    const bool yoko = !gsp_sub(c, r[A0], eq::sound_h::W_YOKO, 0);
    if (yoko) {
        r[A0] = rd_word(c, actors.attacker + P::GETUP_TIME);
        set_result_flags(c, r[A0]);
        if (r[A0]) {
            native::hit(yoko_down);
            native::hit(run_miss);
            c->c = 0;
            return false;
        }
        gsp_sub(c, distance, 5, 0);
        if (distance < 5) {
            native::hit(run_near);
            c->c = 1;
            return true;
        }
    }
    gsp_sub(c, distance, 2, 0);
    const bool reaches = distance <= 2;
    c->c = reaches;
    native::hit(reaches ? run_near : run_miss);
    return reaches;
}

void disable_hit_check(gsp_t *c)
{
    native::hit(hit_disabled);
    const auto address = c->r[A10] + P::ANIMODE;
    const auto mode = rd_word(c, address);
    GSP_NZ(c, mode);
    c->v = 0;
    c->r[A0] = mode & ~N::MODE_CHECKHIT;
    c->z = c->r[A0] == 0;
    gsp_st(c, address, 0, c->r[A0]);
}

bool register_hits(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    if (!register_wrestler_hit(sym, error)) return false;
    bind_process_ptrs(s);
    bind_projectile_collision(s);
    A = {s("process_ptrs"), s("round_tickcount"), s("plyr1_objlist"), s("plyr2_objlist"), s("neutral_objlist"),
         s("x1"), s("x2"), s("y1"), s("y2"), s("z1"), s("z2"),
         s("check_collisions")};
    const auto disable = s("wres_collis_off"), run = s("good_run_hit");
    if (!error.empty()) return false;
    if (!gsp_native_register(run, 1, [](gsp_t *c) {
            running_strike_reaches(c, {c->r[A10], c->r[A13]});
            return returns(c);
        }, "good_run_hit") ||
        !gsp_native_register(disable, 1, [](gsp_t *c) { disable_hit_check(c); return returns(c); }, "wres_collis_off") ||
        !gsp_native_register(A.entry, 1, entry, "check_collisions (C++)")) {
        error = "cannot register collision checks";
        return false;
    }
    return true;
}

}  // namespace wwf::game
