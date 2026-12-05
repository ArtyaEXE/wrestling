// Keeping a wrestler inside the ropes or the arena's fences (WRESTLE.ASM confine_wrestler), rewritten in C++.
//
// In the ring: the top and bottom ropes (z) and the left and right ropes (x, slanted: per-z line tables). Pushed past
// one, the wrestler is put back against it - with whoever it holds - may climb out (ck_climb_out_*), and the first
// hit of a flying wrestler bounces it and wobbles the rope. Outside: the arena's edges (z) and fences (x), then the
// ring's apron from outside (it may climb in, ck_climb_in_*). A runner hitting a gate stops, takes damage and falls or
// bounces back; a zombie hitting the edge transforms. CAN_MOVE_DIR gets the directions it may not move in.
//
#include "game/fighter_motion.h"
#include "game/arena_bounds.h"
#include "game/climb.h"
#include "game/getup_meter.h"
#include "game/lifebar.h"
#include "game/match_roster.h"
#include "game/mproc.h"
#include "game/reaction_animations.h"
#include "game/reactions.h"
#include "game/ropes.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <optional>
#include <string>
#include "game/native_entries.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace R = eq::ring;
namespace Dm = eq::damage;
namespace D = eq::display;

struct Addr {
    uint32_t pcnt, vln_left_rope, vln_right_rope, vln_left_fence, vln_right_fence, vln_left_matedge2,
        vln_right_matedge2;
    uint32_t entry, roster;
} A;

using native::Probe;
using native::hit;
Probe attached("final_confine: attached: confined again"), unattended("final_confine: no attached wrestler");
Probe p_in("confine (C++): in the ring"), p_out("confine (C++): outside"), p_free("confine (C++): not confined"),
    p_top("confine (C++): ring: past the top rope"), p_bot("confine (C++): ring: past the bottom rope"),
    p_left("confine (C++): ring: past the left rope"), p_right("confine (C++): ring: past the right rope"),
    p_rope_held("confine (C++): ring: past a rope holding someone"),
    p_rope_held_bounce("confine (C++): ring: past a rope holding someone: both bounce"),
    p_rope_bounce("confine (C++): ring: a first hit: bounced off the rope"),
    p_arena_z("confine (C++): outside: the arena's edge (z)"), p_fence("confine (C++): outside: a fence"),
    p_fence_held("confine (C++): outside: a fence, holding someone"),
    p_apron_z("confine (C++): outside: the apron, top or bottom"), p_apron_x("confine (C++): outside: the apron, side"),
    p_gate("confine (C++): ran into a gate"), p_gate_fall("confine (C++): ran into a gate again: falls back"),
    p_zombie("confine (C++): a zombie at the edge transforms");

struct Bounds : BoundsScratch {
    const uint32_t fighter;
    const bool original_caller;
    Bounds(gsp_t *c, uint32_t actor, bool original) : BoundsScratch{}, fighter(actor), original_caller(original)
    {
        reload(c);
        blocked = 0;
    }
    void flush(gsp_t *c) const { if (original_caller) publish_bounds_scratch(c, *this); }
    void reload(gsp_t *c) { if (original_caller) load_bounds_scratch(c, *this); }
    void block(uint32_t directions) { blocked |= directions; }
    void compare(gsp_t *c, uint32_t lhs, uint32_t rhs) const
    {
        if (original_caller) gsp_sub(c, lhs, rhs, 0);
    }
};

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

bool cross_rope(gsp_t *c, Bounds &r, ExitRope rope, RopeCrossing crossing)
{
    r.flush(c);
    const auto result = try_cross_rope(c, r.fighter, rope, crossing, r.blocked);
    r.reload(c);
    r.blocked = result.blocked_directions;
    return result.ok;
}

uint32_t line_x(gsp_t *c, Bounds &r, uint32_t line)
{
    const auto sample = sample_ring_line(c, line, rd_word(c, r.fighter + P::OBJ_ZPOSINT));
    r.a1 = sample.cursor;
    r.a0 = sample.x;
    return sample.x;
}

struct SideContact {
    uint32_t box_edge, boundary;
};

std::optional<SideContact> side_contact(gsp_t *c, Bounds &r, uint32_t line, bool left, bool rope)
{
    const auto edge = r.a5 = rd_word(c, r.fighter + (left ? P::OBJ_COLLX1 : P::OBJ_COLLX2));
    r.a6 = line;
    const auto reaches = [&](uint32_t x) {
        if (rope) r.compare(c, edge, x);
        return left ? s32(edge) <= s32(x) : s32(edge) >= s32(x);
    };
    if (!reaches(r.a0 = rd_word(c, line))) return std::nullopt;
    const auto boundary = line_x(c, r, line);
    if (!reaches(boundary)) return std::nullopt;
    return SideContact{edge, boundary};
}

bool wobble(gsp_t *c, Bounds &r, uint32_t rope, bool keep)
{
    r.flush(c);
    const auto result = bounce_arena_rope(c, rope, r.blocked, keep, r.original_caller);
    r.reload(c);
    r.blocked = result.blocked_directions;
    return result.ok;
}

// Past a side rope, holding someone (A5: him; `sign`: +1 the left rope, -1 the right): both bounce off - unless on the
// ground - and the rope wobbles.
bool held_at_rope(gsp_t *c, Bounds &r, uint32_t partner, int sign, uint32_t rope)
{
    hit(p_rope_held);
    const auto floor = r.a0 = fighter_word(c, r.fighter, FighterWord::ground_height);
    const auto height = r.a1 = rd_word(c, r.fighter + P::OBJ_YPOSINT);
    r.compare(c, height, floor);
    if (height == floor) return true;
    const uint32_t out = sign > 0 ? 0x40000u : static_cast<uint32_t>(-0x40000);
    const auto velocity = r.a14 = rd_long(c, r.fighter + P::OBJ_XVEL);
    if (velocity != out) {
        if (sign < 0) r.a5 = partner;
        const auto partner_velocity = r.a14 = rd_long(c, partner + P::OBJ_XVEL);
        if (!partner_velocity || partner_velocity == out) return true;
    }
    hit(p_rope_held_bounce);
    r.a14 = out;
    wr_long(c, r.fighter + P::OBJ_XVEL, out);
    if (sign < 0) r.a5 = partner;
    wr_long(c, partner + P::OBJ_XVEL, out);
    if (s32(r.a14 = rd_long(c, r.fighter + P::OBJ_YVEL)) <= 0x30000 &&
        s32(r.a14 = rd_long(c, partner + P::OBJ_YVEL)) <= 0x30000) {
        r.a14 = 0x30000;
        wr_long(c, r.fighter + P::OBJ_YVEL, 0x30000);
        wr_long(c, partner + P::OBJ_YVEL, 0x30000);
    }
    return wobble(c, r, rope, true);
}

// Put back against a side rope (alone): it may climb out; a flying wrestler's first hit bounces it (x speed +-3, the
// low word 1 marks the hit) and wobbles the rope.
bool alone_at_rope(gsp_t *c, Bounds &r, SideContact side, int sign, uint32_t rope)
{
    const auto x = r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT);
    const auto shift = side.boundary - side.box_edge;
    if (sign > 0) {  // flush against the rope: x moved by the box's overlap
        r.a14 = x - side.box_edge;
    } else {
        r.a5 = side.box_edge - x;
    }
    const auto bound = x + shift;
    set_fighter_word(c, r.fighter, FighterWord::x_bound, bound);
    wr_long(c, r.fighter + P::OBJ_XPOS, r.a0 = bound << 16);
    if ((r.a0 = fighter_word(c, r.fighter, FighterWord::ring_level)) != 0) return true;
    if (!cross_rope(c, r, ExitRope::side, RopeCrossing::leave)) return false;
    if ((r.a0 = fighter_word(c, r.fighter, FighterWord::move_direction)) != 0) return true;
    const auto velocity = r.a0 = rd_long(c, r.fighter + P::OBJ_XVEL);
    if (!velocity) return true;
    const auto floor = r.a0 = fighter_word(c, r.fighter, FighterWord::ground_height);
    const auto height = r.a1 = rd_word(c, r.fighter + P::OBJ_YPOSINT);
    if (floor == height) return true;
    // The rope direction is ORed into this velocity at the end of the pass.
    const auto rebound = sign > 0 ? 0x00030001u : 0xFFFD0001u;
    r.blocked = rebound;
    wr_long(c, r.fighter + P::OBJ_XVEL, rebound);
    const auto prior_bounce = r.a0 = velocity & 0xFFFF;
    if (prior_bounce == 1) return true;  // bounced already
    hit(p_rope_bounce);
    return wobble(c, r, rope, false);
}

// In the ring.
bool in_ring(gsp_t *c, Bounds &r)
{
    hit(p_in);
    // the top and bottom ropes
    r.a0 = R::RING_TOP;
    const auto z = r.a5 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const auto z_back = [&](ExitRope rope, uint32_t bound) {
        set_fighter_word(c, r.fighter, FighterWord::z_bound, bound);
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a0 = bound << 16);
        return cross_rope(c, r, rope, RopeCrossing::leave);
    };
    if (s32(z) <= s32(R::RING_TOP)) {
        if (z != R::RING_TOP) {
            hit(p_top);
            if (!z_back(ExitRope::top, R::RING_TOP)) return false;
        }
        r.block(G::MOVE_UP);
    } else if (r.a0 = R::RING_BOT, s32(z) >= s32(R::RING_BOT)) {
        if (z != R::RING_BOT) {
            hit(p_bot);
            if (!z_back(ExitRope::bottom, R::RING_BOT)) return false;
        }
        r.block(G::MOVE_DOWN);
    } else {
        r.a14 = 0;
        set_fighter_word(c, r.fighter, FighterWord::z_bound, 0);
    }
    if (const auto left = side_contact(c, r, A.vln_left_rope, true, true)) {
        if (left->box_edge != left->boundary) {
            hit(p_left);
            if (const auto partner = r.a14 = grapple_partner(c, r.fighter)) {
                const auto shift = r.a0 = left->boundary - left->box_edge;
                wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) + shift);
                r.a5 = partner;
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
                if (!held_at_rope(c, r, partner, +1, G::ROPE_LEFT)) return false;
            } else if (!alone_at_rope(c, r, *left, +1, G::ROPE_LEFT)) {
                return false;
            }
        }
        r.block(G::MOVE_LEFT);
        return true;
    }
    const auto right = side_contact(c, r, A.vln_right_rope, false, true);
    if (!right) return true;
    if (right->box_edge != right->boundary) {
        hit(p_right);
        if (const auto partner = r.a14 = grapple_partner(c, r.fighter)) {
            const auto shift = r.a5 = right->box_edge - right->boundary;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) - shift);
            r.a0 = partner;
            wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) - shift);
            if (!held_at_rope(c, r, partner, -1, G::ROPE_RIGHT)) return false;
        } else if (!alone_at_rope(c, r, *right, -1, G::ROPE_RIGHT)) {
            return false;
        }
    }
    r.block(G::MOVE_RIGHT);
    return true;
}

// Outside: the arena's edges and fences; then the apron (from `cont_x`).
bool outside(gsp_t *c, Bounds &r)
{
    hit(p_out);
    r.a0 = R::ARENA_TOP;
    const auto depth = r.a5 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const auto z_back = [&](uint32_t bound) {
        hit(p_arena_z);
        set_fighter_word(c, r.fighter, FighterWord::z_bound, bound);
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a0 = bound << 16);
    };
    if (s32(depth) <= s32(R::ARENA_TOP)) {
        if (depth != R::ARENA_TOP) z_back(R::ARENA_TOP);
        r.block(G::MOVE_UP);
    } else if (r.a0 = R::ARENA_BOT, s32(depth) >= s32(R::ARENA_BOT)) {
        if (depth != R::ARENA_BOT) z_back(R::ARENA_BOT);
        r.block(G::MOVE_DOWN);
    }
    // A fence moves both wrestlers when they are linked.
    if (const auto left = side_contact(c, r, A.vln_left_fence, true, false)) {
        if (left->box_edge != left->boundary) {
            hit(p_fence);
            r.a1 = left->boundary;
            const auto shift = r.a0 = left->boundary - left->box_edge;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) + shift);
            set_fighter_word(c, r.fighter, FighterWord::x_bound, left->boundary);
            if (const auto partner = r.a5 = grapple_partner(c, r.fighter)) {
                hit(p_fence_held);
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
                set_fighter_word(c, partner, FighterWord::x_bound, left->boundary);
            }
        }
        r.block(G::MOVE_LEFT);
    } else if (const auto right = side_contact(c, r, A.vln_right_fence, false, false)) {
        if (right->box_edge != right->boundary) {
            hit(p_fence);
            const auto shift = r.a5 = right->box_edge - right->boundary;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) - shift);
            set_fighter_word(c, r.fighter, FighterWord::x_bound, right->boundary);
            if (const auto partner = r.a1 = grapple_partner(c, r.fighter)) {
                hit(p_fence_held);
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) - shift);
                set_fighter_word(c, partner, FighterWord::x_bound, right->boundary);
            }
        }
        r.block(G::MOVE_RIGHT);
    }
    // The apron pushes an outside wrestler toward the nearer side or end.
    const auto x = r.a5 = rd_word(c, r.fighter + P::OBJ_XPOSINT);
    const bool right = s32(x) > s32(R::RING_X_CENTER);
    const auto apron = r.a6 = right ? A.vln_right_matedge2 : A.vln_left_matedge2;
    const auto apron_x = line_x(c, r, apron);
    if (!apron_x) return true;
    const auto box_edge = rd_word(c, r.fighter + (right ? P::OBJ_COLLX1 : P::OBJ_COLLX2));
    if (right) r.a0 = box_edge;
    const auto x_overlap = r.a8 = right ? apron_x - box_edge : box_edge - apron_x;
    auto locals = current_process_locals(c);
    locals.a8 = x_overlap;
    if (!r.original_caller) publish_process_locals(c, locals);
    if (s32(x_overlap) < 0) return true;
    const auto z = r.a4 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const bool top = s32(z) <= s32(R::RING_Z_CENTER);
    const auto z_bound = rd_word(c, apron + (top ? 0x10 : 0x30));
    if (top) r.a0 = z_bound;
    const auto z_overlap = r.a9 = top ? z - z_bound : z_bound - z;
    locals.a9 = z_overlap;
    if (!r.original_caller) publish_process_locals(c, locals);
    if (s32(z_overlap) <= s32(x_overlap)) {
        hit(p_apron_z);
        set_fighter_word(c, r.fighter, FighterWord::z_bound, z_bound);
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a4 = z_bound << 16);
        r.block(top ? G::MOVE_DOWN : G::MOVE_UP);
        return cross_rope(c, r, top ? ExitRope::top : ExitRope::bottom, RopeCrossing::enter);
    }
    hit(p_apron_x);
    const auto shift = right ? x_overlap : 0u - x_overlap;
    const auto x_bound = x + shift;
    set_fighter_word(c, r.fighter, FighterWord::x_bound, x_bound);
    wr_long(c, r.fighter + P::OBJ_XPOS, r.a5 = x_bound << 16);
    r.block(right ? G::MOVE_LEFT : G::MOVE_RIGHT);
    if (const auto partner = r.a0 = grapple_partner(c, r.fighter))
        wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
    return cross_rope(c, r, ExitRope::side, RopeCrossing::enter);
}

// Outside, after the edges: a runner into a gate, a zombie at the edge.
bool after_outside(gsp_t *c, Bounds &r)
{
    const auto blocked = r.blocked;
    constexpr uint32_t sideways = G::MOVE_LEFT | G::MOVE_RIGHT;
    set_fighter_word(c, r.fighter, FighterWord::allowed_directions, blocked);
    const auto mode = r.a0 = fighter_word(c, r.fighter, FighterWord::mode);
    r.compare(c, mode, P::MODE_DEAD);
    if (mode == P::MODE_DEAD) {
        r.blocked &= sideways;
        if (!r.blocked) return true;
        r.a14 = rd_word(c, r.fighter + P::STATUS_FLAGS);
        if (!((r.a14 >> P::B_ZOMBIE) & 1) || !((r.a14 >> P::B_CAN_XFORM) & 1)) return true;
        hit(p_zombie);
        r.flush(c);
        const bool ok = replace_arena_zombie(c, r.fighter);
        r.reload(c);
        return ok;
    }
    r.compare(c, mode, P::MODE_RUNNING);
    if (mode != P::MODE_RUNNING) return true;
    r.a2 = 0x30000;
    if (!(blocked & G::MOVE_LEFT)) {
        r.compare(c, 0, r.a2);
        r.a2 = 0u - 0x30000u;
        if (!(blocked & G::MOVE_RIGHT)) return true;
    }
    const auto rebound = r.a2;
    // running away from the gate it stands at: nothing
    const auto limited = fighter_word(c, r.fighter, FighterWord::allowed_directions);
    const auto facing = r.a14 = fighter_word(c, r.fighter, FighterWord::facing);
    if (!(r.a0 = limited & facing & sideways)) return true;
    hit(p_gate);
    wr_long(c, r.fighter + P::OBJ_XVEL, rebound);
    if (fighter_word(c, r.fighter, FighterWord::mode) != P::MODE_DEAD)  // SETMODE NORMAL
        set_fighter_word(c, r.fighter, FighterWord::mode, P::MODE_NORMAL);
    r.a0 = 0x30000;
    wr_long(c, r.fighter + P::OBJ_YVEL, r.a0);
    r.a0 = 0;
    wr_word(c, r.fighter + P::RUN_TIME, 0);
    // a second gate within three seconds: falls back (FACETBL); else bounces off (FACE24TBL: up or down)
    const auto elapsed = r.a14 = rd_long(c, A.pcnt) - rd_long(c, r.fighter + P::HIT_GATE_TIME);
    const auto character = r.a0 = fighter_word(c, r.fighter, FighterWord::character);
    uint32_t script;
    if (s32(elapsed) < s32(3 * D::TSEC)) {
        hit(p_gate_fall);
        script = impact_animation(character, ImpactAnimation::fall_back);
    } else {
        r.a14 = facing;
        script = facing_reaction_animation(FacingReactionAnimation::gate_bounce, character, (facing & G::MOVE_UP) != 0);
    }
    r.a0 = script;
    r.flush(c);
    const bool animation_started = start_fighter_animation(c, r.fighter, script, AnimationStart::restart);
    const bool played = animation_started && play_fixed_sound(c, 0xC5);
    r.reload(c);
    if (!played) return false;
    const auto tick = r.a14 = rd_long(c, A.pcnt);
    wr_long(c, r.fighter + P::HIT_GATE_TIME, tick);
    r.flush(c);
    const bool damaged = apply_environment_damage(c, fighter_word(c, r.fighter, FighterWord::roster_slot), -s32(Dm::D_GATE_CRASH)).has_value();
    const bool ok = damaged && withdraw_wrestler_meter(c, r.fighter, r.original_caller);
    r.reload(c);
    return ok;
}

int entry(gsp_t *c)  // final_confine calls it too
{
    return confine_wrestler(c) ? returns(c) : 1;
}

}  // namespace

bool initialize_ring_lines(gsp_t *c, const Symbols &symbols)
{
    // RING.EQU endpoints in world coordinates. Each side has its own slope.
    struct Line {
        const char *table;
        int top_x, top_z, bottom_x, bottom_z;
    };
    constexpr Line lines[] = {
        {"vln_right_rope", R::RING_TOP_RIGHT, R::RING_TOP, R::RING_BOT_RIGHT, R::RING_BOT},
        {"vln_left_rope", R::RING_TOP_LEFT, R::RING_TOP, R::RING_BOT_LEFT, R::RING_BOT},
        {"vln_right_matedge", R::MAT_TOP_RIGHT, R::MAT_TOP, R::MAT_BOT_RIGHT, R::MAT_BOT},
        {"vln_left_matedge", R::MAT_TOP_LEFT, R::MAT_TOP, R::MAT_BOT_LEFT, R::MAT_BOT},
        {"vln_right_matedge2", R::MAT2_TOP_RIGHT, R::MAT2_TOP, R::MAT2_BOT_RIGHT, R::MAT2_BOT},
        {"vln_left_matedge2", R::MAT2_TOP_LEFT, R::MAT2_TOP, R::MAT2_BOT_LEFT, R::MAT2_BOT},
        {"vln_right_fence", R::ARENA_TOP_RIGHT, R::ARENA_TOP, R::ARENA_BOT_RIGHT, R::ARENA_BOT},
        {"vln_left_fence", R::ARENA_TOP_LEFT, R::ARENA_TOP, R::ARENA_BOT_LEFT, R::ARENA_BOT},
    };
    for (const auto &line : lines) {
        auto address = symbols(line.table);
        if (!address) return false;
        for (int coordinate : {line.top_x, line.top_z, line.bottom_x, line.bottom_z}) {
            write_raw(c, address, 16, coordinate);
            address += 16;
        }
        // WRESTLE::set_up_line_tables truncates the 16.16 increment once and advances
        // before storing even the first sample. Both ends of the Z range are indexed.
        constexpr int unit = 1 << 16;
        const int samples = line.bottom_z - line.top_z + 1;
        const int step = (line.bottom_x - line.top_x) * unit / samples;
        int x = line.top_x * unit;
        for (int i = 0; i < samples; ++i) {
            x += step;
            write_raw(c, address, 16, static_cast<uint32_t>(x) >> 16);
            address += 16;
        }
    }
    return true;
}

static bool bound_fighter(gsp_t *c, Bounds &r)
{
    const auto animation = r.a0 = fighter_track(c, r.fighter, FighterTrack::main).read(TrackWord::mode);
    if (!(animation & (1u << N::MODE_NOCONFINE_BIT))) {
        const auto mode = r.a0 = fighter_word(c, r.fighter, FighterWord::mode);
        r.compare(c, mode, P::MODE_ATTACHED);
        if (mode != P::MODE_ATTACHED) {
            if ((r.a0 = fighter_word(c, r.fighter, FighterWord::ring_level)) != 0)
                return outside(c, r) && after_outside(c, r);
            if (!in_ring(c, r)) return false;
            set_fighter_word(c, r.fighter, FighterWord::allowed_directions, r.blocked);
            return true;
        }
    }
    hit(p_free);
    set_fighter_word(c, r.fighter, FighterWord::allowed_directions, 0);
    return true;
}

bool apply_wrestler_bounds(gsp_t *c, uint32_t fighter, bool original_caller)
{
    Bounds r(c, fighter, original_caller);
    const bool ok = bound_fighter(c, r);
    r.flush(c);
    return ok;
}

bool update_wrestler_bounds(gsp_t *c, uint32_t actor) { return apply_wrestler_bounds(c, actor, false); }

void record_grapple_pass(bool holding) { hit(holding ? attached : unattended); }

bool update_grapple_bounds(gsp_t *c, bool caller_has_return_slot)
{
    for (unsigned index = 0; index < G::NUM_WRES; ++index) {
        const auto fighter = wrestler_at_slot(c, A.roster + 32 * index);
        if (!fighter) continue;
        const bool holding = grapple_partner(c, fighter) != 0;
        record_grapple_pass(holding);
        if (!holding) continue;
        rebuild_collision_box(c, fighter);
        // The original saves its actor and two loop values before calling the bounds routine.
        // Preserve the resulting depth for effects and diagnostics.
        const ActorFrame actor(c, fighter, caller_has_return_slot ? 4 : 5);
        if (!update_wrestler_bounds(c, fighter)) return false;
    }
    return true;
}

void bind_wrestler_bounds(const Symbols &s)
{
    bind_match_roster(s);
    bind_rope_commands(s);
    bind_getup_control(s);
    bind_sound_effects(s);
    bind_health_adjustment(s);
    bind_gate_reaction(s);
    bind_climb_exits(s);
    A = {s("PCNT"), s("vln_left_rope"), s("vln_right_rope"), s("vln_left_fence"), s("vln_right_fence"),
         s("vln_left_matedge2"), s("vln_right_matedge2"),
         s("confine_wrestler"), s("process_ptrs")};
    bind_grapple_roster(A.roster);
}

bool register_confine(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_wrestler_bounds(s);
    const auto final=s("final_confine");
    if (!error.empty()) return false;
    if (!register_native(final,1,[](gsp_t *c){return confine_attached_wrestlers(c) ? returns(c) : 1;},"final_confine") ||
        !register_native(A.entry, 1, entry, "confine_wrestler (C++)")) {
        error = "cannot register confine_wrestler (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
