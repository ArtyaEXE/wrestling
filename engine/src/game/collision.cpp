// Collisions between wrestlers (COLLIS.ASM), being rewritten in C++. So far: set_collision_boxes.
#include <string>

#include "game/game.h"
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

int entry(gsp_t *c)  // the original calls it too
{
    set_collision_boxes(c);
    return returns(c);
}

int overlap_entry(gsp_t *c)  // and this (reset_for_round2)
{
    overlap_collision(c);
    return returns(c);
}

}  // namespace

// The wrestler's collision box: x and y from its image's (the animation frame's IANI3 point: x offset, y offset,
// width, height - mirrored when flipped), z a depth around it: 60, 30 on the ground, 10 running.
// A0, A1, A4 as the original leaves them.
void set_collision_boxes(gsp_t *c)
{
    hit(p_box);
    const uint32_t w = c->r[A13];
    const uint32_t frame = c->r[A4] = rd_long(c, w + P::CUR_FRAME);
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
    const uint32_t x = rd_word(c, w + P::OBJ_XPOSINT), xoff = rd_word(c, frame + S::IANI3X),
                   width = c->r[A1] = rd_word(c, frame + S::IANI3Z);
    if ((rd_word(c, w + P::OBJ_CONTROL) >> D::B_FLIPH) & 1) {
        hit(p_box_flipped);
        wr_word(c, w + P::OBJ_COLLX2, x - xoff);
        wr_word(c, w + P::OBJ_COLLX1, c->r[A0] = x - xoff - width);
    } else {
        wr_word(c, w + P::OBJ_COLLX1, x + xoff);
        wr_word(c, w + P::OBJ_COLLX2, c->r[A0] = x + xoff + width);
    }
}

// Wrestlers don't walk through each other: overlapping another's box (not a dead one, not one that may be overlapped,
// not one holding us), the wrestler is pushed out the shorter way - in x, or in z (always when running; in x a
// wrestler on the ground counts half, and an overlap deeper than 3Dh goes by z). Walking along that axis, it also
// drifts 3 along the other, to slide round. Not for zombies, wrestlers on the ground, dead ones, nor runners at a
// wrestler on the ground (they run through).
// The original loops in A9-A11 (the process's locals) and leaves A0-A11, A14 so: the machine's registers here.
void overlap_collision(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t me = r[A13];
    const auto my = [&](uint32_t f) { return rd_word(c, me + f); };
    if (((r[A14] = my(P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) return;
    hit(p_overlap);
    for (r[A9] = OV.process_ptrs, r[A10] = G::NUM_WRES; r[A10] != 0; r[A10]--) {
        const uint32_t other = r[A11] = rd_long(c, r[A9]);
        r[A9] += 32;
        if (!other || other == me) continue;
        const auto his = [&](uint32_t f) { return rd_word(c, other + f); };
        if ((r[A14] = his(P::PLYRMODE)) == P::MODE_DEAD) continue;
        if (((r[A0] = his(P::ANIMODE)) >> N::MODE_OVERLAP_BIT) & 1) continue;
        if ((r[A0] = rd_long(c, other + P::ATTACH_PROC)) == me) continue;
        r[A0] = my(P::PLYRMODE);
        if (r[A0] == P::MODE_ONGROUND || r[A0] == P::MODE_DEAD) continue;
        if (r[A0] == P::MODE_RUNNING || r[A0] == P::MODE_BOUNCING) {  // runs through one on the ground
            r[A0] = rd_word(c, rd_long(c, OV.process_ptrs + 32 * my(P::CLOSEST_NUM)) + P::PLYRMODE);
            if (r[A0] == P::MODE_ONGROUND) continue;
        }
        if (((r[A0] = my(P::ANIMODE)) >> N::MODE_OVERLAP_BIT) & 1) continue;
        // the overlaps: right (ROX), left (LOX), bottom (BOZ), top (TOZ); y must overlap too
        r[A1] = his(P::OBJ_COLLX1);
        if (s32(r[A5] = my(P::OBJ_COLLX2) - r[A1]) <= 0) continue;
        r[A0] = my(P::OBJ_COLLX1);
        if (s32(r[A6] = his(P::OBJ_COLLX2) - r[A0]) <= 0) continue;
        r[A1] = his(P::OBJ_COLLZ1);
        if (s32(r[A7] = my(P::OBJ_COLLZ2) - r[A1]) <= 0) continue;
        r[A0] = my(P::OBJ_COLLZ1);
        if (s32(r[A8] = his(P::OBJ_COLLZ2) - r[A0]) <= 0) continue;
        r[A0] = his(P::OBJ_COLLY1);
        if (s32(r[A1] = my(P::OBJ_COLLY2) - r[A0]) <= 0) continue;
        r[A1] = my(P::OBJ_COLLY1);
        if (s32(r[A0] = his(P::OBJ_COLLY2) - r[A1]) <= 0) continue;
        const int32_t rox = s32(r[A5]), lox = s32(r[A6]), boz = s32(r[A7]), toz = s32(r[A8]);
        bool by_z = (r[A0] = my(P::PLYRMODE)) == P::MODE_RUNNING;
        if (!by_z) {
            r[A0] = static_cast<uint32_t>(rox < lox ? rox : lox);
            r[A1] = static_cast<uint32_t>(boz < toz ? boz : toz);
            if ((r[A14] = his(P::PLYRMODE)) == P::MODE_ONGROUND) r[A0] >>= 1;
            by_z = s32(r[A0]) > s32(r[A1]) || s32(r[A1]) > 0x3D;
        }
        const auto add = [&](uint32_t f, int32_t d) {
            wr_word(c, me + f, r[A14] = my(f) + static_cast<uint32_t>(d));
        };
        if (!by_z) {
            hit(p_overlap_x);
            r[A0] = my(P::OBJ_XPOSINT) + static_cast<uint32_t>(rox > lox ? lox : -rox);
            wr_word(c, me + P::OBJ_XPOSINT, r[A0]);
            if ((r[A0] = my(P::MOVE_DIR)) == 0 || (r[A0] &= G::MOVE_UP | G::MOVE_DOWN) != 0) return;
            hit(p_overlap_drift);
            r[A0] = static_cast<uint32_t>(boz > toz ? 3 : -3);
            add(P::OBJ_ZPOSINT, s32(r[A0]));
        } else {
            hit(p_overlap_z);
            r[A0] = my(P::OBJ_ZPOSINT) + static_cast<uint32_t>(boz > toz ? toz : -boz);
            wr_word(c, me + P::OBJ_ZPOSINT, r[A0]);
            if ((r[A0] = my(P::MOVE_DIR)) == 0 || (r[A0] &= G::MOVE_LEFT | G::MOVE_RIGHT) != 0) return;
            hit(p_overlap_drift);
            r[A0] = static_cast<uint32_t>(rox > lox ? 3 : -3);
            add(P::OBJ_XPOSINT, s32(r[A0]));
        }
        return;
    }
}

bool register_collision(const SymbolLookup &sym, std::string &error)
{
    entry_addr = native::need(sym, "set_collision_boxes", error);
    OV.entry = native::need(sym, "overlap_collision", error);
    OV.process_ptrs = native::need(sym, "process_ptrs", error);
    if (!error.empty()) return false;
    if (!gsp_native_register(entry_addr, 1, entry, "set_collision_boxes (C++)") ||
        !gsp_native_register(OV.entry, 1, overlap_entry, "overlap_collision (C++)")) {
        error = "cannot register the collisions (C++)";
        return false;
    }
    return true;
}

}  // namespace wwf::game
