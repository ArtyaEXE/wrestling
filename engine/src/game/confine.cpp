// Keeping a wrestler inside the ropes or the arena's fences (WRESTLE.ASM confine_wrestler), rewritten in C++.
//
// In the ring: the top and bottom ropes (z) and the left and right ropes (x, slanted: per-z line tables). Pushed past
// one, the wrestler is put back against it - with whoever it holds - may climb out (ck_climb_out_*), and the first
// hit of a flying wrestler bounces it and wobbles the rope. Outside: the arena's edges (z) and fences (x), then the
// ring's apron from outside (it may climb in, ck_climb_in_*). A runner hitting a gate stops, takes damage and falls or
// bounces back; a zombie hitting the edge transforms. CAN_MOVE_DIR gets the directions it may not move in.
//
// The C++ geometry takes an explicit fighter. The scratch results are still
// visible to the climb and effect routines and to translated callers.
#include "game/match_roster.h"
#include "game/ropes.h"
#include "game/sound_effects.h"
#include <string>

#include "game/lifebar.h"
#include "game/getup_meter.h"
#include "game/climb.h"
#include <optional>
#include "xlat/eq.h"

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
        vln_right_matedge2, fall_back_tbl, bncoff_gate;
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

struct Bounds {
    const uint32_t fighter;
    uint32_t blocked = 0;
    uint32_t &a0, &a1, &a2, &a4, &a5, &a6, &direction_output, &a8, &a9, &a14;
    Bounds(gsp_t *c, uint32_t actor)
        : fighter(actor), a0(c->r[A0]), a1(c->r[A1]), a2(c->r[A2]), a4(c->r[A4]), a5(c->r[A5]), a6(c->r[A6]),
          direction_output(c->r[A7]), a8(c->r[A8]), a9(c->r[A9]), a14(c->r[A14])
    {
        set_blocked(0);
    }
    void set_blocked(uint32_t value) { blocked = direction_output = value; }
    void block(uint32_t directions) { set_blocked(blocked | directions); }
};

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

bool cross_rope(gsp_t *c, Bounds &r, ExitRope rope, RopeCrossing crossing)
{
    const auto result = try_cross_rope(c, r.fighter, rope, crossing, r.blocked);
    r.set_blocked(result.blocked_directions);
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
        if (rope) gsp_sub(c, edge, x, 0);
        return left ? s32(edge) <= s32(x) : s32(edge) >= s32(x);
    };
    if (!reaches(r.a0 = rd_word(c, line))) return std::nullopt;
    const auto boundary = line_x(c, r, line);
    if (!reaches(boundary)) return std::nullopt;
    return SideContact{edge, boundary};
}

// The rope wobbles (rope_command ROPE_BOUNCEIO) with its sound; A0 and A5 kept on the stack meanwhile, as the original.
bool wobble(gsp_t *c, Bounds &r, uint32_t rope, bool keep)
{
    const uint32_t a0 = r.a0, a5 = r.a5, saved = keep ? 64 : 0;
    c->r[SP] -= saved;
    const bool direct = c->running_slice == GSP_DIRECT_TASK && c->r[A3] != 0x211 && try_bounce_side_rope(c, rope);
    const bool moved = direct || call_cpp<send_rope_command>(c, {{A0, rope}, {A2, 1}, {A1, G::ROPE_BOUNCEIO}});
    const bool ok = moved && call_cpp<play_sound_effect>(c, {{A0, 0x3C}});
    c->r[SP] += saved;
    if (keep) r.a0 = a0, r.a5 = a5;
    r.set_blocked(r.direction_output);
    return ok;
}

// Past a side rope, holding someone (A5: him; `sign`: +1 the left rope, -1 the right): both bounce off - unless on the
// ground - and the rope wobbles.
bool held_at_rope(gsp_t *c, Bounds &r, int sign, uint32_t rope)
{
    hit(p_rope_held);
    r.a0 = rd_word(c, r.fighter + P::GROUND_Y);
    r.a1 = rd_word(c, r.fighter + P::OBJ_YPOSINT);
    if (gsp_sub(c, r.a1, r.a0, 0) == 0) return true;
    const uint32_t out = sign > 0 ? 0x40000u : static_cast<uint32_t>(-0x40000);
    bool set = false;
    r.a14 = rd_long(c, r.fighter + P::OBJ_XVEL);
    if (r.a14 != 0 && r.a14 == out) {
        set = true;
    } else {
        if (sign < 0) r.a5 = rd_long(c, r.fighter + P::ATTACH_PROC);
        r.a14 = rd_long(c, r.a5 + P::OBJ_XVEL);
        set = r.a14 != 0 && r.a14 != out;
    }
    if (!set) return true;
    hit(p_rope_held_bounce);
    r.a14 = out;
    wr_long(c, r.fighter + P::OBJ_XVEL, r.a14);
    if (sign < 0) r.a5 = rd_long(c, r.fighter + P::ATTACH_PROC);
    wr_long(c, r.a5 + P::OBJ_XVEL, r.a14);
    if (s32(r.a14 = rd_long(c, r.fighter + P::OBJ_YVEL)) <= 0x30000 &&
        s32(r.a14 = rd_long(c, r.a5 + P::OBJ_YVEL)) <= 0x30000) {
        r.a14 = 0x30000;
        wr_long(c, r.fighter + P::OBJ_YVEL, r.a14);
        wr_long(c, r.a5 + P::OBJ_YVEL, r.a14);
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
    wr_word(c, r.fighter + P::X_BOUND, bound);
    wr_long(c, r.fighter + P::OBJ_XPOS, r.a0 = bound << 16);
    if ((r.a0 = rd_word(c, r.fighter + P::INRING)) != 0) return true;
    if (!cross_rope(c, r, ExitRope::side, RopeCrossing::leave)) return false;
    if ((r.a0 = rd_word(c, r.fighter + P::MOVE_DIR)) != 0) return true;
    if ((r.a0 = rd_long(c, r.fighter + P::OBJ_XVEL)) == 0) return true;
    r.a0 = rd_word(c, r.fighter + P::GROUND_Y);
    r.a1 = rd_word(c, r.fighter + P::OBJ_YPOSINT);
    if (r.a0 == r.a1) return true;
    r.a0 = rd_long(c, r.fighter + P::OBJ_XVEL);
    // The rope direction is ORed into this velocity at the end of the pass.
    const auto rebound = sign > 0 ? 0x00030001u : 0xFFFD0001u;
    r.set_blocked(rebound);
    wr_long(c, r.fighter + P::OBJ_XVEL, rebound);
    r.a0 &= 0xFFFF;
    if (r.a0 == 1) return true;  // bounced already
    hit(p_rope_bounce);
    return wobble(c, r, rope, false);
}

// In the ring.
bool in_ring(gsp_t *c, Bounds &r)
{
    hit(p_in);
    // the top and bottom ropes
    r.a0 = R::RING_TOP;
    r.a5 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const auto z_back = [&](ExitRope rope) {
        wr_word(c, r.fighter + P::Z_BOUND, r.a0);
        r.a0 <<= 16;
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a0);
        return cross_rope(c, r, rope, RopeCrossing::leave);
    };
    if (s32(r.a5) <= s32(r.a0)) {
        if (r.a5 != r.a0) {
            hit(p_top);
            if (!z_back(ExitRope::top)) return false;
        }
        r.block(G::MOVE_UP);
    } else if (r.a0 = R::RING_BOT, s32(r.a5) >= s32(r.a0)) {
        if (r.a5 != r.a0) {
            hit(p_bot);
            if (!z_back(ExitRope::bottom)) return false;
        }
        r.block(G::MOVE_DOWN);
    } else {
        r.a14 = 0;
        wr_word(c, r.fighter + P::Z_BOUND, 0);
    }
    if (const auto left = side_contact(c, r, A.vln_left_rope, true, true)) {
        if (left->box_edge != left->boundary) {
            hit(p_left);
            if (const auto partner = r.a14 = rd_long(c, r.fighter + P::ATTACH_PROC)) {
                const auto shift = r.a0 = left->boundary - left->box_edge;
                wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) + shift);
                r.a5 = partner;
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
                if (!held_at_rope(c, r, +1, G::ROPE_LEFT)) return false;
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
        if (const auto partner = r.a14 = rd_long(c, r.fighter + P::ATTACH_PROC)) {
            const auto shift = r.a5 = right->box_edge - right->boundary;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) - shift);
            r.a0 = partner;
            wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) - shift);
            if (!held_at_rope(c, r, -1, G::ROPE_RIGHT)) return false;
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
    r.a5 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const auto z_back = [&] {
        hit(p_arena_z);
        wr_word(c, r.fighter + P::Z_BOUND, r.a0);
        r.a0 <<= 16;
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a0);
    };
    if (s32(r.a5) <= s32(r.a0)) {
        if (r.a5 != r.a0) z_back();
        r.block(G::MOVE_UP);
    } else if (r.a0 = R::ARENA_BOT, s32(r.a5) >= s32(r.a0)) {
        if (r.a5 != r.a0) z_back();
        r.block(G::MOVE_DOWN);
    }
    // A fence moves both wrestlers when they are linked.
    if (const auto left = side_contact(c, r, A.vln_left_fence, true, false)) {
        if (left->box_edge != left->boundary) {
            hit(p_fence);
            r.a1 = left->boundary;
            const auto shift = r.a0 = left->boundary - left->box_edge;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) + shift);
            wr_word(c, r.fighter + P::X_BOUND, left->boundary);
            if (const auto partner = r.a5 = rd_long(c, r.fighter + P::ATTACH_PROC)) {
                hit(p_fence_held);
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
                wr_word(c, partner + P::X_BOUND, left->boundary);
            }
        }
        r.block(G::MOVE_LEFT);
    } else if (const auto right = side_contact(c, r, A.vln_right_fence, false, false)) {
        if (right->box_edge != right->boundary) {
            hit(p_fence);
            const auto shift = r.a5 = right->box_edge - right->boundary;
            wr_word(c, r.fighter + P::OBJ_XPOSINT, r.a14 = rd_word(c, r.fighter + P::OBJ_XPOSINT) - shift);
            wr_word(c, r.fighter + P::X_BOUND, right->boundary);
            if (const auto partner = r.a1 = rd_long(c, r.fighter + P::ATTACH_PROC)) {
                hit(p_fence_held);
                wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) - shift);
                wr_word(c, partner + P::X_BOUND, right->boundary);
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
    if (s32(x_overlap) < 0) return true;
    const auto z = r.a4 = rd_word(c, r.fighter + P::OBJ_ZPOSINT);
    const bool top = s32(z) <= s32(R::RING_Z_CENTER);
    const auto z_bound = rd_word(c, apron + (top ? 0x10 : 0x30));
    if (top) r.a0 = z_bound;
    const auto z_overlap = r.a9 = top ? z - z_bound : z_bound - z;
    if (s32(z_overlap) <= s32(x_overlap)) {
        hit(p_apron_z);
        wr_word(c, r.fighter + P::Z_BOUND, z_bound);
        wr_long(c, r.fighter + P::OBJ_ZPOS, r.a4 = z_bound << 16);
        r.block(top ? G::MOVE_DOWN : G::MOVE_UP);
        return cross_rope(c, r, top ? ExitRope::top : ExitRope::bottom, RopeCrossing::enter);
    }
    hit(p_apron_x);
    const auto shift = right ? x_overlap : 0u - x_overlap;
    const auto x_bound = x + shift;
    wr_word(c, r.fighter + P::X_BOUND, x_bound);
    wr_long(c, r.fighter + P::OBJ_XPOS, r.a5 = x_bound << 16);
    r.block(right ? G::MOVE_LEFT : G::MOVE_RIGHT);
    if (const auto partner = r.a0 = rd_long(c, r.fighter + P::ATTACH_PROC))
        wr_word(c, partner + P::OBJ_XPOSINT, r.a14 = rd_word(c, partner + P::OBJ_XPOSINT) + shift);
    return cross_rope(c, r, ExitRope::side, RopeCrossing::enter);
}

// Outside, after the edges: a runner into a gate, a zombie at the edge.
bool after_outside(gsp_t *c, Bounds &r)
{
    const auto blocked = r.blocked;
    constexpr uint32_t sideways = G::MOVE_LEFT | G::MOVE_RIGHT;
    wr_word(c, r.fighter + P::CAN_MOVE_DIR, blocked);
    const auto mode = r.a0 = rd_word(c, r.fighter + P::PLYRMODE);
    if (gsp_sub(c, mode, P::MODE_DEAD, 0) == 0) {
        r.set_blocked(blocked & sideways);
        if (!r.blocked) return true;
        r.a14 = rd_word(c, r.fighter + P::STATUS_FLAGS);
        if (!((r.a14 >> P::B_ZOMBIE) & 1) || !((r.a14 >> P::B_CAN_XFORM) & 1)) return true;
        hit(p_zombie);
        return call_cpp<replace_wrestler>(c, {{A0, 1}});
    }
    if (gsp_sub(c, mode, P::MODE_RUNNING, 0) != 0) return true;
    r.a2 = 0x30000;
    if (!(blocked & G::MOVE_LEFT)) {
        r.a2 = gsp_sub(c, 0, r.a2, 0);
        if (!(blocked & G::MOVE_RIGHT)) return true;
    }
    const auto rebound = r.a2;
    // running away from the gate it stands at: nothing
    const auto limited = rd_word(c, r.fighter + P::CAN_MOVE_DIR);
    const auto facing = r.a14 = rd_word(c, r.fighter + P::FACING_DIR);
    if (!(r.a0 = limited & facing & sideways)) return true;
    hit(p_gate);
    wr_long(c, r.fighter + P::OBJ_XVEL, rebound);
    if (rd_word(c, r.fighter + P::PLYRMODE) != P::MODE_DEAD)  // SETMODE NORMAL
        wr_word(c, r.fighter + P::PLYRMODE, P::MODE_NORMAL);
    r.a0 = 0x30000;
    wr_long(c, r.fighter + P::OBJ_YVEL, r.a0);
    r.a0 = 0;
    wr_word(c, r.fighter + P::RUN_TIME, 0);
    // a second gate within three seconds: falls back (FACETBL); else bounces off (FACE24TBL: up or down)
    const auto elapsed = r.a14 = rd_long(c, A.pcnt) - rd_long(c, r.fighter + P::HIT_GATE_TIME);
    const auto character = r.a0 = rd_word(c, r.fighter + P::WRESTLERNUM);
    uint32_t script;
    if (s32(elapsed) < s32(3 * D::TSEC)) {
        hit(p_gate_fall);
        script = rd_long(c, A.fall_back_tbl + 32 * character);
    } else {
        r.a14 = facing;
        script = rd_long(c, A.bncoff_gate + 64 * character + (facing & G::MOVE_UP ? 0 : 32));
    }
    r.a0 = script;
    const bool animation_started = c->running_slice == GSP_DIRECT_TASK
        ? start_fighter_animation(c, r.fighter, script, AnimationStart::restart)
        : call_cpp<change_anim1a>(c);
    if (!animation_started || !call_cpp<play_sound_effect>(c, {{A0, 0xC5}})) return false;
    r.a14 = rd_long(c, A.pcnt);
    wr_long(c, r.fighter + P::HIT_GATE_TIME, r.a14);
    if (!apply_environment_damage(c, rd_word(c, r.fighter + P::PLYRNUM), -s32(Dm::D_GATE_CRASH)))
        return false;
    return call_cpp<hide_getup_meter>(c);
}

int entry(gsp_t *c)  // final_confine calls it too
{
    confine_wrestler(c);
    return c->stop ? 1 : returns(c);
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
            gsp_wr(c, address, 16, coordinate);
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
            gsp_wr(c, address, 16, static_cast<uint32_t>(x) >> 16);
            address += 16;
        }
    }
    return true;
}

void update_wrestler_bounds(gsp_t *c, uint32_t actor)
{
    Bounds r(c, actor);
    bool confined = !(((r.a0 = rd_word(c, r.fighter + P::ANIMODE)) >> N::MODE_NOCONFINE_BIT) & 1) &&
                    gsp_sub(c, r.a0 = rd_word(c, r.fighter + P::PLYRMODE), P::MODE_ATTACHED, 0) != 0;
    if (!confined) {
        hit(p_free);
    } else if ((r.a0 = rd_word(c, r.fighter + P::INRING)) != 0) {
        if (outside(c, r)) after_outside(c, r);
        return;
    } else if (!in_ring(c, r)) {
        return;
    }
    wr_word(c, r.fighter + P::CAN_MOVE_DIR, r.blocked);
}

void confine_wrestler(gsp_t *c) { update_wrestler_bounds(c, Process(c).base); }

bool confine_attached_wrestlers(gsp_t *c)
{
    auto &r=c->r;
    r[A1]=G::NUM_WRES; r[A2]=A.roster;
    save_register(c,r[A13]);
    do {
        r[A13]=gsp_ld(c,r[A2],1); r[A2]+=c->fs[1]; set_result_flags(c,r[A13]);
        if (!r[A13]) continue;
        r[A0]=gsp_ld(c,r[A13]+P::ATTACH_PROC,1); set_result_flags(c,r[A0]);
        if (!r[A0]) { native::hit(unattended); continue; }
        native::hit(attached);
        gsp_push(c,r[A1]); gsp_push(c,r[A2]);
        { const Frame frame(c); set_collision_boxes(c); }
        { const Frame frame(c); confine_wrestler(c); }
        if (c->stop) return false;
        r[A2]=gsp_pop(c); r[A1]=gsp_pop(c);
    } while (--r[A1]);
    r[A13]=restore_register(c);
    return true;
}

void bind_wrestler_bounds(const Symbols &s)
{
    bind_match_roster(s);
    bind_rope_commands(s);
    bind_getup_control(s);
    bind_sound_effects(s);
    bind_health_adjustment(s);
    bind_climb_exits(s);
    A = {s("PCNT"), s("vln_left_rope"), s("vln_right_rope"), s("vln_left_fence"), s("vln_right_fence"),
         s("vln_left_matedge2"), s("vln_right_matedge2"), s("fall_back_tbl"), s("bncoff_gate"),
         s("confine_wrestler"), s("process_ptrs")};
}

bool register_confine(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_wrestler_bounds(s);
    const auto final=s("final_confine");
    if (!error.empty()) return false;
    if (!gsp_native_register(final,1,[](gsp_t *c){return confine_attached_wrestlers(c) ? returns(c) : 1;},"final_confine") ||
        !gsp_native_register(A.entry, 1, entry, "confine_wrestler (C++)")) {
        error = "cannot register confine_wrestler (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
