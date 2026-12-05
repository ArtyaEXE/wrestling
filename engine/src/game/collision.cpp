// Collision boxes and wrestler separation (COLLIS.ASM).
#include <algorithm>
#include <string>

#include "game/collision.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace D = eq::display;
namespace S = eq::sys;
namespace G = eq::game;
namespace N = eq::anim;

uint32_t entry_addr;
struct Overlap {
    uint32_t entry, process_ptrs;
} OV;

using native::Probe;
using native::hit;
Probe p_box("collision (C++): a box"), p_box_ground("collision (C++): a box: on the ground (thin)"),
    p_box_running("collision (C++): a box: running (thinner)"), p_box_flipped("collision (C++): a box: flipped"),
    p_overlap("collision (C++): overlaps checked"), p_overlap_x("collision (C++): overlap: pushed out in x"),
    p_overlap_z("collision (C++): overlap: pushed out in z"),
    p_overlap_drift("collision (C++): overlap: drifts along the other axis");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

}  // namespace

// X and Y come from the animation frame's offsets and dimensions.
// Z depth depends on the wrestler's current mode.
CollisionBoxResult build_collision_box(gsp_t *c, uint32_t w)
{
    hit(p_box);
    const uint32_t frame = rd_long(c, w + P::CUR_FRAME);
    uint32_t zoff = static_cast<uint32_t>(-30), depth = 60;
    const uint32_t mode = rd_word(c, w + P::PLYRMODE);
    if (mode == P::MODE_ONGROUND) {
        hit(p_box_ground);
        zoff = static_cast<uint32_t>(-15), depth = 30;
    } else if (mode == P::MODE_RUNNING) {
        hit(p_box_running);
        zoff = static_cast<uint32_t>(-5), depth = 10;
    }
    wr_word(c, w + P::OBJ_BOXZOFF, zoff);
    wr_word(c, w + P::OBJ_BOXDEPTH, depth);
    const uint32_t y2 = rd_word(c, w + P::OBJ_YPOSINT) - rd_word(c, frame + S::IANI3Y);
    wr_word(c, w + P::OBJ_COLLY2, y2);
    wr_word(c, w + P::OBJ_COLLY1, y2 - rd_word(c, frame + S::IANI3ID));
    const uint32_t z1 = rd_word(c, w + P::OBJ_ZPOSINT) + rd_word(c, w + P::OBJ_BOXZOFF);
    wr_word(c, w + P::OBJ_COLLZ1, z1);
    wr_word(c, w + P::OBJ_COLLZ2, z1 + rd_word(c, w + P::OBJ_BOXDEPTH));
    const auto x = rd_word(c, w + P::OBJ_XPOSINT);
    const auto xoff = rd_word(c, frame + S::IANI3X);
    const auto width = rd_word(c, frame + S::IANI3Z);
    const bool flipped = (rd_word(c, w + P::OBJ_CONTROL) >> D::B_FLIPH) & 1;
    const auto edge = flipped ? x - xoff : x + xoff;
    if (flipped) {
        hit(p_box_flipped);
        wr_word(c, w + P::OBJ_COLLX2, edge);
        wr_word(c, w + P::OBJ_COLLX1, edge - width);
    } else {
        wr_word(c, w + P::OBJ_COLLX1, edge);
        wr_word(c, w + P::OBJ_COLLX2, edge + width);
    }
    return {frame, edge, width, flipped};
}

namespace {

// Wrestlers don't walk through each other: overlapping another's box (not a dead one, not one that may be overlapped,
// not one holding us), the wrestler is pushed out the shorter way - in x, or in z (always when running; in x a
// wrestler on the ground counts half, and an overlap deeper than 3Dh goes by z). Walking along that axis, it also
// drifts 3 along the other, to slide round. Not for zombies, wrestlers on the ground, dead ones, nor runners at a
// wrestler on the ground (they run through).
// Publish the original observations without using them as inputs to the rules.
template <class Publish>
void separate_wrestler(gsp_t *c, uint32_t me, Publish publish)
{
    const auto my = [&](uint32_t f) { return rd_word(c, me + f); };
    if ((publish(A14, my(P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) return;
    hit(p_overlap);
    publish(A9, OV.process_ptrs);
    publish(A10, G::NUM_WRES);
    for (unsigned i = 0; i < G::NUM_WRES; ++i, publish(A10, G::NUM_WRES - i)) {
        const auto next = OV.process_ptrs + 32 * i;
        const auto other = publish(A11, wrestler_at_slot(c, next));
        publish(A9, next + 32);
        if (!other || other == me) continue;
        const auto his = [&](uint32_t f) { return rd_word(c, other + f); };
        const auto other_mode = publish(A14, his(P::PLYRMODE));
        if (other_mode == P::MODE_DEAD) continue;
        if ((publish(A0, his(P::ANIMODE)) >> N::MODE_OVERLAP_BIT) & 1) continue;
        if (publish(A0, rd_long(c, other + P::ATTACH_PROC)) == me) continue;
        const auto mode = publish(A0, my(P::PLYRMODE));
        if (mode == P::MODE_ONGROUND || mode == P::MODE_DEAD) continue;
        if (mode == P::MODE_RUNNING || mode == P::MODE_BOUNCING) {
            const auto closest = wrestler_at_slot(c, OV.process_ptrs + 32 * my(P::CLOSEST_NUM));
            if (publish(A0, rd_word(c, closest + P::PLYRMODE)) == P::MODE_ONGROUND) continue;
        }
        if ((publish(A0, my(P::ANIMODE)) >> N::MODE_OVERLAP_BIT) & 1) continue;
        // the overlaps: right (ROX), left (LOX), bottom (BOZ), top (TOZ); y must overlap too
        const auto rox = s32(publish(A5, my(P::OBJ_COLLX2) - publish(A1, his(P::OBJ_COLLX1))));
        if (rox <= 0) continue;
        const auto lox = s32(publish(A6, his(P::OBJ_COLLX2) - publish(A0, my(P::OBJ_COLLX1))));
        if (lox <= 0) continue;
        const auto boz = s32(publish(A7, my(P::OBJ_COLLZ2) - publish(A1, his(P::OBJ_COLLZ1))));
        if (boz <= 0) continue;
        const auto toz = s32(publish(A8, his(P::OBJ_COLLZ2) - publish(A0, my(P::OBJ_COLLZ1))));
        if (toz <= 0) continue;
        if (s32(publish(A1, my(P::OBJ_COLLY2) - publish(A0, his(P::OBJ_COLLY1)))) <= 0) continue;
        if (s32(publish(A0, his(P::OBJ_COLLY2) - publish(A1, my(P::OBJ_COLLY1)))) <= 0) continue;
        const bool running = publish(A0, mode) == P::MODE_RUNNING;
        bool by_z = running;
        if (!running) {
            const auto x = std::min(rox, lox);
            publish(A0, x);
            const auto z = std::min(boz, toz);
            publish(A1, z);
            const bool grounded = publish(A14, other_mode) == P::MODE_ONGROUND;
            const auto x_distance = grounded ? s32(publish(A0, x / 2)) : x;
            by_z = x_distance > z || z > 0x3D;
        }
        const auto axis = by_z ? P::OBJ_ZPOSINT : P::OBJ_XPOSINT;
        const auto drift_axis = by_z ? P::OBJ_XPOSINT : P::OBJ_ZPOSINT;
        const auto drift_mask = by_z ? (G::MOVE_LEFT | G::MOVE_RIGHT) : (G::MOVE_UP | G::MOVE_DOWN);
        const int32_t dx = rox > lox ? lox : -rox;
        const int32_t dz = boz > toz ? toz : -boz;
        hit(by_z ? p_overlap_z : p_overlap_x);
        wr_word(c, me + axis, publish(A0, my(axis) + (by_z ? dz : dx)));
        const auto direction = publish(A0, my(P::MOVE_DIR));
        if (direction && !publish(A0, direction & drift_mask)) {
            hit(p_overlap_drift);
            const auto drift = publish(A0, (by_z ? dx : dz) > 0 ? 3u : uint32_t(-3));
            wr_word(c, me + drift_axis, publish(A14, my(drift_axis) + drift));
        }
        return;
    }
}

int entry(gsp_t *c)
{
    set_collision_boxes(c);
    return returns(c);
}

int overlap_entry(gsp_t *c)
{
    overlap_collision(c);
    return returns(c);
}

}  // namespace

void rebuild_collision_box(gsp_t *c, uint32_t fighter)
{
    build_collision_box(c, fighter);
}

void separate_colliding_wrestler(gsp_t *c, uint32_t fighter)
{
    auto locals = current_process_locals(c);
    separate_wrestler(c, fighter, [&locals](Reg reg, uint32_t value) {
        switch (reg) {
        case A8: locals.a8 = value; break;
        case A9: locals.a9 = value; break;
        case A10: locals.a10 = value; break;
        case A11: locals.a11 = value; break;
        default: break;
        }
        return value;
    });
    publish_process_locals(c, locals);
}

OverlapResult capture_collision_outputs(gsp_t *c, uint32_t fighter)
{
    OverlapResult result;
    separate_wrestler(c, fighter, [&result](Reg reg, uint32_t value) {
        result.values[reg] = value;
        result.written |= uint16_t(1u << reg);
        return value;
    });
    return result;
}

bool register_collision(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    entry_addr = s("set_collision_boxes");
    OV.entry = s("overlap_collision");
    OV.process_ptrs = s("process_ptrs");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry_addr, 1, entry, "set_collision_boxes (C++)") ||
        !gsp_native_register(OV.entry, 1, overlap_entry, "overlap_collision (C++)")) {
        error = "cannot register the collisions (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
