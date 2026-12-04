// Hits (COLLIS.ASM check_collisions, object_collisions), rewritten in C++.
//
// Every tick, the match visits attackers in ascending roster order on even ticks and descending order on odd ticks.
// Each attacker visits targets in ascending order. After each target attempt, MODE_STATUS stops the whole scan even
// if the subsequent reaction rejected the strike. A contact is filtered out on a wrestler who can't be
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

struct CollisionBounds {
    uint32_t x1, x2, y1, y2, z1, z2;
};

constexpr CollisionBounds projectile_fields{Sp::SP_COLLX1, Sp::SP_COLLX2, Sp::SP_COLLY1,
    Sp::SP_COLLY2, Sp::SP_COLLZ1, Sp::SP_COLLZ2};
constexpr CollisionBounds wrestler_fields{P::OBJ_COLLX1, P::OBJ_COLLX2, P::OBJ_COLLY1,
    P::OBJ_COLLY2, P::OBJ_COLLZ1, P::OBJ_COLLZ2};

// Write each projectile's collision bounds from its current sprite and offsets.
void set_spobj_boxes(gsp_t *c, uint32_t list)
{
    uint32_t *r = c->r;
    for (auto o = rd_long(c, list); o; o = rd_long(c, o + Sp::SP_NEXT)) {
        const auto field = [&](uint32_t offset) { return rd_word(c, o + offset); };
        const auto y = field(Sp::SP_OBJ_YPOSINT) + field(Sp::SP_YOFF);
        const auto z = field(Sp::SP_OBJ_ZPOSINT) + field(Sp::SP_ZOFF);
        const auto x = field(Sp::SP_OBJ_XPOSINT), offset = field(Sp::SP_XOFF), width = field(Sp::SP_WIDTH);
        const bool flipped = field(Sp::SP_OBJCONTROL) & D::M_FLIPH;
        const auto left = flipped ? x - offset - width : x + offset;
        wr_word(c, o + projectile_fields.x1, left);
        wr_word(c, o + projectile_fields.x2, left + width);
        wr_word(c, o + projectile_fields.y1, y);
        wr_word(c, o + projectile_fields.y2, y + field(Sp::SP_HEIGHT));
        wr_word(c, o + projectile_fields.z1, z);
        wr_word(c, o + projectile_fields.z2, z + field(Sp::SP_DEPTH));
        r[A1] = flipped ? left : left + width;
        r[A14] = width;
    }
    r[A0] = 0;
}

bool touches(gsp_t *c, const CollisionBounds &bounds, uint32_t target, const CollisionBounds &fields)
{
    const auto edge = [&](uint32_t offset) { return s32(c->r[A14] = rd_word(c, target + offset)); };
    return edge(fields.x2) >= s32(bounds.x1) && edge(fields.x1) <= s32(bounds.x2) &&
           edge(fields.y2) >= s32(bounds.y1) && edge(fields.y1) <= s32(bounds.y2) &&
           edge(fields.z2) >= s32(bounds.z1) && edge(fields.z1) <= s32(bounds.z2);
}

CollisionBounds projectile_box(gsp_t *c, uint32_t projectile)
{
    const auto field = [&](uint32_t offset) { return rd_word(c, projectile + offset); };
    const CollisionBounds bounds{field(projectile_fields.x1), field(projectile_fields.x2),
        field(projectile_fields.y1), field(projectile_fields.y2), field(projectile_fields.z1), field(projectile_fields.z2)};
    // Preserve the operands visible to the original routines at the collision boundary.
    uint32_t *r = c->r;
    r[A0] = bounds.x1;
    r[A1] = bounds.x2;
    r[A2] = bounds.y1;
    r[A3] = bounds.y2;
    r[A4] = bounds.z1;
    r[A5] = bounds.z2;
    return bounds;
}

bool find_projectile_pair(gsp_t *c, uint32_t first_list, uint32_t second_list)
{
    uint32_t *r = c->r;
    r[A7] = second_list;
    for (auto first = rd_long(c, first_list); first; first = rd_long(c, first + Sp::SP_NEXT)) {
        r[A6] = first;
        auto second = rd_long(c, second_list);
        r[A8] = second;
        if (!second) return true;
        const auto bounds = projectile_box(c, first);
        for (; second; second = rd_long(c, second + Sp::SP_NEXT)) {
            r[A8] = second;
            if (!touches(c, bounds, second, projectile_fields)) continue;
            hit(p_obj_obj);
            return call_cpp<collide_projectiles>(c, {}, 1, first, second);
        }
        r[A8] = 0;
    }
    r[A6] = 0;
    return true;
}

bool find_projectile_hit(gsp_t *c, uint32_t list)
{
    uint32_t *r = c->r;
    const Pushed keep(c, {A13});
    for (auto projectile = rd_long(c, list); projectile; projectile = rd_long(c, projectile + Sp::SP_NEXT)) {
        r[A10] = projectile;
        const auto bounds = projectile_box(c, projectile);
        for (uint32_t index = 0; index < G::NUM_WRES; ++index) {
            const auto slot = A.process_ptrs + 32 * index;
            const auto wrestler = rd_long(c, slot);
            r[A7] = slot + 32;
            r[A6] = G::NUM_WRES - index;
            if (!wrestler) continue;
            if (((r[A14] = rd_word(c, wrestler + P::ANIMODE)) >> N::MODE_NOCOLLIS_BIT) & 1) continue;
            if (!touches(c, bounds, wrestler, wrestler_fields)) continue;
            hit(p_obj_wrestler);
            return call_cpp<react_special>(c, {}, 1, ProjectileContact{projectile, wrestler, bounds.z1});
        }
        r[A6] = 0;
    }
    r[A10] = 0;
    return true;
}

bool object_collisions(gsp_t *c)
{
    for (uint32_t list : {A.plyr1_objlist, A.plyr2_objlist, A.neutral_objlist}) {
        const Frame f(c);
        set_spobj_boxes(c, list);
    }
    if (rd_long(c, A.plyr1_objlist) || rd_long(c, A.plyr2_objlist) || rd_long(c, A.neutral_objlist)) hit(p_objects);
    {
        const Frame f(c);
        if (!find_projectile_pair(c, A.plyr1_objlist, A.plyr2_objlist)) return false;
    }
    for (uint32_t list : {A.plyr1_objlist, A.plyr2_objlist, A.neutral_objlist}) {
        const Frame f(c);
        if (!find_projectile_hit(c, list)) return false;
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

bool allows_attack_contact(gsp_t *c, const AttackBox &box, StrikeActors actors)
{
    uint32_t *r = c->r;
    const auto [atk, vic] = actors;
    const auto a = [&](uint32_t f) { return rd_word(c, atk + f); };
    const auto v = [&](uint32_t f) { return rd_word(c, vic + f); };
    if (((r[A0] = v(P::ANIMODE)) >> N::MODE_NOCOLLIS_BIT) & 1) return false;
    if ((r[A0] = a(P::IMMOBILIZE_TIME)) != 0) return false;
    // the attack box against the victim's
    struct Edge { uint16_t attack; uint32_t projection, target; };
    const Edge sides[] = {{box.x1, A.x1, P::OBJ_COLLX2}, {box.x2, A.x2, P::OBJ_COLLX1},
                          {box.y1, A.y1, P::OBJ_COLLY2}, {box.y2, A.y2, P::OBJ_COLLY1},
                          {box.z1, A.z1, P::OBJ_COLLZ2}, {box.z2, A.z2, P::OBJ_COLLZ1}};
    for (int i = 0; i < 6; i++) {
        const auto &edge = sides[i];
        const auto attack = c->fs[0] != 16 ? rd_word(c, edge.projection) :
            c->fe[0] ? gsp_sext(edge.attack, 16) : edge.attack;
        r[A0] = attack;
        const auto target = v(edge.target);
        r[A1] = target;
        if (i % 2 == 0 ? s32(target) < s32(attack) : s32(target) > s32(attack)) return false;
    }
    hit(p_touch);
    if (((r[A0] = a(P::STATUS_FLAGS)) >> P::B_SMART_ATTACK) & 1)
        if ((r[A0] = rd_long(c, atk + P::SMART_TARGET)) != vic) return false;
    if ((r[A14] = a(P::COMBO_COUNT)) != 0)
        if ((r[A14] = rd_long(c, atk + P::WHOIHIT)) != vic) return false;
    if ((r[A0] = v(P::PLYRMODE)) == P::MODE_DEAD) {
        if (has_teammate(c, vic, Teammates::living)) {
            hit(p_dead_mates);
            return false;
        }
        r[A14] = a(P::ATTACK_MODE);
        if (r[A14] == P::AMODE_PUPPET || r[A14] == P::AMODE_PUPPET2) {
            hit(p_puppet);
            return false;
        }
    }
    if (((r[A14] = v(P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) return false;
    if (!(((r[A14] = a(P::STATUS_FLAGS)) >> P::B_DID_PIN) & 1) && (((r[A14] = v(P::STATUS_FLAGS)) >> P::B_PINNED) & 1)) {
        hit(p_pinned);
        return false;
    }
    r[A0] = a(P::INRING);
    if ((r[A14] = v(P::INRING)) != r[A0]) return false;
    if ((r[A14] = a(P::ATTACK_MODE)) == P::AMODE_PUSH) {
        r[A14] = v(P::PLYRMODE);
        if (r[A14] == P::MODE_INAIR || r[A14] == P::MODE_INAIR2) return false;
    }
    if (((r[A14] = rd_long(c, vic + P::STATUS_FLAGS)) >> P::B_PUSH) & 1) {
        r[A14] = a(P::ATTACK_MODE);
        if (r[A14] != P::AMODE_FLYKICK && r[A14] != P::AMODE_BSTOMP && r[A14] != P::AMODE_BLBOWDROP) {
            hit(p_push);
            return false;
        }
    }
    return true;
}

void mark_attack_contact(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [atk, vic] = actors;
    const auto a = [&](uint32_t f) { return rd_word(c, atk + f); };
    const auto v = [&](uint32_t f) { return rd_word(c, vic + f); };
    auto mode = a(P::ANIMODE);
    if (mode & N::MODE_WAITHITOPP) {
        hit(p_waithit);
        mode &= ~N::MODE_WAITHITOPP;
        wr_word(c, atk + P::ANIMODE, mode);
        wr_word(c, atk + P::ANICNT, 0);
        wr_word(c, atk + P::ANICNT2, 0);
        mode = a(P::ANIMODE);
    }
    const bool blocked = v(P::PLYRMODE) == P::MODE_BLOCK;
    if (blocked) hit(p_blocker);
    wr_word(c, atk + P::HITBLOCKER, blocked);

    const auto ax = a(P::OBJ_XPOSINT), vx = v(P::OBJ_XPOSINT);
    const auto az = rd_long(c, atk + P::OBJ_ZPOS), vz = rd_long(c, vic + P::OBJ_ZPOS);
    const auto horizontal = s32(ax) <= s32(vx) ? G::MOVE_LEFT : G::MOVE_RIGHT;
    const auto vertical = s32(az) <= s32(vz) ? G::MOVE_UP : G::MOVE_DOWN;
    const auto side = horizontal | vertical;
    wr_word(c, vic + P::PLYR_HIT_SIDE, side);
    wr_word(c, atk + P::PLYR_HIT_SIDE, side);
    wr_word(c, atk + P::ANIMODE, r[A0] = mode | N::MODE_STATUS);
    r[A1] = az;
    r[A2] = vz;
    r[A14] = vertical;
    hit(p_hit);
}

enum class ContactScan { next_target, stop_scan, fault };

struct ContactStep {
    ContactScan scan;
    uint32_t attacker;
};

ContactStep check_attack_contact(gsp_t *c, const AttackBox &box, StrikeActors actors)
{
    auto attacker = actors.attacker;
    {
        const Pushed keep(c, {A4, A5});
        const Frame frame(c);
        if (allows_attack_contact(c, box, actors)) {
            mark_attack_contact(c, actors);
            if (!call_cpp<resolve_wrestler_strike>(c, {}, 1, actors)) return {ContactScan::fault, attacker};
            // The remaining legacy reactions can return a different fighter in A10.
            attacker = c->r[A10];
        }
    }
    // The original samples the returned attacker's mode even after a target was filtered out.
    const auto mode = rd_word(c, attacker + P::ANIMODE);
    c->r[A0] = mode;
    return {mode & N::MODE_STATUS ? ContactScan::stop_scan : ContactScan::next_target, attacker};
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
    const bool odd = (rd_word(c, A.round_tickcount) & 1) != 0;
    if (odd) hit(p_odd);
    r[A0] = odd;
    for (uint32_t visited = 0; visited < G::NUM_WRES; ++visited) {
        const auto index = odd ? G::NUM_WRES - 1 - visited : visited;
        const auto slot = A.process_ptrs + 32 * index;
        auto attacker = rd_long(c, slot);
        // Preserve the cursor for callbacks and for the task's outgoing compatibility state.
        r[A4] = odd ? slot : slot + 32;
        r[A5] = G::NUM_WRES - visited;
        r[A10] = attacker;
        if (!attacker) continue;
        const auto mode = rd_word(c, attacker + P::ANIMODE);
        r[A0] = mode;
        if (!(mode & N::MODE_CHECKHIT)) continue;
        hit(p_attacker);
        const Pushed outer(c, {A4, A5});
        const auto box = [&] {
            const Frame f(c);
            return measure_attack_box(c, attacker);
        }();
        for (uint32_t target = 0; target < G::NUM_WRES; ++target) {
            const auto target_slot = A.process_ptrs + 32 * target;
            const auto victim = rd_long(c, target_slot);
            r[A4] = target_slot + 32;
            r[A5] = G::NUM_WRES - target;
            r[A13] = victim;
            if (!victim || victim == attacker) continue;
            const auto step = check_attack_contact(c, box, {attacker, victim});
            if (step.scan == ContactScan::fault) return false;
            if (step.scan == ContactScan::stop_scan) return true;
            attacker = step.attacker;
        }
    }
    r[A5] = 0;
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

void disable_hit_check(gsp_t *c, uint32_t fighter)
{
    native::hit(hit_disabled);
    const auto address = fighter + P::ANIMODE;
    const auto mode = rd_word(c, address);
    GSP_NZ(c, mode);
    c->v = 0;
    c->r[A0] = mode & ~N::MODE_CHECKHIT;
    c->z = c->r[A0] == 0;
    gsp_st(c, address, 0, c->r[A0]);
}

void disable_hit_check(gsp_t *c) { disable_hit_check(c, c->r[A10]); }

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
