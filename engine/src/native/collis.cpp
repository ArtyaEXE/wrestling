// COLLIS.ASM: collision boxes and checks between wrestlers. Leaves first (see wrestle.cpp for the pattern).
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// Object / wrestler fields (bit offsets).
constexpr uint32_t OBJ_XPOSINT = 0x110, OBJ_YPOSINT = 0x130, OBJ_ZPOSINT = 0x150, OBJ_BOXZOFF = 0x1A0;
constexpr uint32_t OBJ_BOXDEPTH = 0x1D0, OBJ_COLLX1 = 0x1E0, OBJ_COLLX2 = 0x1F0, OBJ_COLLY1 = 0x200;
constexpr uint32_t OBJ_COLLY2 = 0x210, OBJ_COLLZ1 = 0x220, OBJ_COLLZ2 = 0x230, PLYRMODE = 0x5C0, ANIMODE = 0x660;
constexpr uint32_t CUR_FRAME = 0x6C0, OBJ_CONTROL = 0x780;
// Image header: the collision box (IANI3X/Y = its offsets, IANI3Z / IANI3ID = its width / height).
constexpr uint32_t IANI3X = 0xB0, IANI3Y = 0xC0, IANI3Z = 0xD0, IANI3ID = 0xE0;
constexpr uint32_t MODE_ONGROUND = 4, MODE_RUNNING = 1, MODE_CHECKHIT_MASK = 0xFFFFFFEFu;
constexpr int B_FLIPH = 4;

constexpr uint32_t SET_COLLISION_BOXES = 0xFFCC9210u, WRES_COLLIS_OFF = 0xFFCCAE10u;
constexpr uint32_t OVERLAP_COLLISION = 0xFFCC8620u, OVERLAP_NEXT = 0xFFCC91E0u, OVERLAP_EXIT = 0xFFCC9200u;
constexpr uint32_t ATTACH_PROC = 0x3E0, MOVE_DIR = 0x4B0, STATUS_FLAGS = 0xB50;
constexpr uint32_t MODE_DEAD = 9, MODE_BOUNCING = 5, NUM_WRES = 7, MOVE_UP_DOWN = 3, MOVE_LEFT_RIGHT = 0xC;
constexpr int B_ZOMBIE = 3, MODE_OVERLAP_BIT = 10;

constexpr uint32_t CHECK_COLLISIONS = 0xFFCC97A0u;
constexpr uint32_t OBJ_ZPOS = 0x140, OBJ_ATTXOFF = 0x240, OBJ_ATTYOFF = 0x250, OBJ_ATTZOFF = 0x260,
                   OBJ_ATTWIDTH = 0x270, OBJ_ATTHEIGHT = 0x280, OBJ_ATTDEPTH = 0x290, WHOIHIT = 0x500,
                   HITBLOCKER = 0x540, PLYR_HIT_SIDE = 0x550, INRING = 0x560, PLYR_SIDE = 0x5B0, ATTACK_MODE = 0x5D0,
                   ANICNT = 0x6B0, ANICNT2 = 0x730, IMMOBILIZE_TIME = 0xAE0, COMBO_COUNT = 0xAF0,
                   SMART_TARGET = 0xCA0;
// Special objects (thrown things): position, box offsets and size, box, next in the list.
constexpr uint32_t SP_OBJ_XPOSINT = 0x110, SP_OBJ_YPOSINT = 0x130, SP_OBJ_ZPOSINT = 0x150, SP_NEXT = 0x160,
                   SP_OBJCONTROL = 0x180, SP_XOFF = 0x290, SP_WIDTH = 0x2A0, SP_YOFF = 0x2B0, SP_HEIGHT = 0x2C0,
                   SP_ZOFF = 0x2D0, SP_DEPTH = 0x2E0, SP_COLLX1 = 0x2F0, SP_COLLX2 = 0x300, SP_COLLY1 = 0x310,
                   SP_COLLY2 = 0x320, SP_COLLZ1 = 0x330, SP_COLLZ2 = 0x340;
// A box as loaded into a0..a5 (x1,x2,y1,y2,z1,z2), and the far ends it is compared with (x2,x1,...).
constexpr uint32_t SP_BOX[6] = {SP_COLLX1, SP_COLLX2, SP_COLLY1, SP_COLLY2, SP_COLLZ1, SP_COLLZ2};
constexpr uint32_t SP_BOX_FAR[6] = {SP_COLLX2, SP_COLLX1, SP_COLLY2, SP_COLLY1, SP_COLLZ2, SP_COLLZ1};
constexpr uint32_t OBJ_BOX_FAR[6] = {OBJ_COLLX2, OBJ_COLLX1, OBJ_COLLY2, OBJ_COLLY1, OBJ_COLLZ2, OBJ_COLLZ1};
constexpr int MODE_CHECKHIT_BIT = 4, MODE_STATUS_BIT = 9, MODE_NOCOLLIS_BIT = 8, MODE_WAITHITOPP_BIT = 14;
constexpr int B_DID_PIN = 1, B_SMART_ATTACK = 4, B_PINNED = 5, B_PUSH = 20;
constexpr uint32_t MODE_STATUS = 0x200, MODE_WAITHITOPP = 0x4000, MODE_INAIR = 2, MODE_BLOCK = 7, MODE_INAIR2 = 0x15;
constexpr uint32_t AMODE_FLYKICK = 3, AMODE_PUSH = 9, AMODE_PUPPET = 0x15, AMODE_BLBOWDROP = 0x19, AMODE_BSTOMP = 0x1A,
                   AMODE_PUPPET2 = 0x1F;
constexpr uint32_t MOVE_UP = 1, MOVE_DOWN = 2, MOVE_LEFT = 4, MOVE_RIGHT = 8;

uint32_t wrestler_hit;

Probe p_collis_off("wres_collis_off");

}  // namespace

namespace {

// a10 = animation variables: stop checking hits (MODE_CHECKHIT off).
bool wres_collis_off(gsp_t *c, Blocks &blk)
{
    hit(p_collis_off);
    LEAF_BLK(WRES_COLLIS_OFF, 4);
    c->r[A0] = mov_ld(c, c->r[A10] + ANIMODE, 0);
    c->r[A0] &= MODE_CHECKHIT_MASK;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A10] + ANIMODE, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}

// REACT5.ASM good_run_hit (a10 = the runner, a13 = the one he ran into): C set if the hit counts - z apart less
// than 2 (Yokozuna, not getting up: less than 5).
constexpr uint32_t GOOD_RUN_HIT = 0xFF9ECC30u, WRESTLER_HIT_A = 0xFF9DB1F0u, WH_R_GRH = 0xFF9DB270u,
                   WH_GOOD = 0xFF9DB290u;
Probe p_grh_good("good_run_hit: yes"), p_grh_bad("good_run_hit: no"), p_wh_crummy("wrestler_hit: a run hit that does not count"),
    p_wh_good("wrestler_hit: a hit (the original)");
bool good_run_hit(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GOOD_RUN_HIT, 8);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x140, 1);                     // OBJ_ZPOS
    c->r[A1] = mov_ld(c, c->r[A10] + 0x140, 1);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    c->r[A1] = abs_(c, c->r[A1]);
    c->r[A1] = gsp_srl(c, c->r[A1], 16);
    c->r[A0] = mov_ld(c, c->r[A10] + 0x590, 0);                     // WRESTLERNUM
    gsp_sub(c, c->r[A0], 3, 0);                                     // Yokozuna
    bool good;
    if (c->z) {
        LEAF_BLK(0xFF9ECCF0u, 2);
        c->r[A0] = mov_ld(c, c->r[A10] + 0x460, 0);                 // GETUP_TIME
        if (!c->z) {
            good = false;
            goto out;
        }
        LEAF_BLK(0xFF9ECD20u, 2);
        gsp_sub(c, c->r[A1], 5, 0);
        if (is_lt(c)) {
            good = true;
            goto out;
        }
    }
    LEAF_BLK(0xFF9ECD50u, 2);                                       // #notyok
    gsp_sub(c, c->r[A1], 2, 0);
    good = !is_gt(c);
out:
    if (good) {
        hit(p_grh_good);
        LEAF_BLK(0xFF9ECD80u, 2);
        c->c = 1;
    } else {
        hit(p_grh_bad);
        LEAF_BLK(0xFF9ECDA0u, 2);
        c->c = 0;
    }
    leaf_rets(c);
    return true;
}

// REACT1.ASM wrestler_hit, its start: a run hit that does not count (good_run_hit) is ignored; any other hit:
// #good_hit (the original).
bool wrestler_hit_at(gsp_t *c, Blocks &blk, bool after)
{
    if (!after) {
        LEAF_BLK(WRESTLER_HIT_A, 3);
        c->r[A14] = mov_ld(c, c->r[A10] + 0x5D0, 0);                // ATTACK_MODE
        gsp_sub(c, c->r[A14], 0x14, 0);                             // AMODE_RUN
        if (!c->z) goto good;
        LEAF_BLK(0xFF9DB240u, 1);
        if (!call_leaf(c, WH_R_GRH, good_run_hit)) return false;
    }
    LEAF_BLK(WH_R_GRH, 1);
    if (c->c) goto good;
    hit(p_wh_crummy);
    LEAF_BLK(0xFF9DB280u, 1);
    leaf_rets(c);
    return true;
good:
    hit(p_wh_good);
    continue_original(c, WH_GOOD);
    return false;
}
bool wrestler_hit_start(gsp_t *c, Blocks &blk) { return wrestler_hit_at(c, blk, false); }
bool wrestler_hit_after(gsp_t *c, Blocks &blk) { return wrestler_hit_at(c, blk, true); }

}  // namespace

bool register_collis(const SymbolLookup &sym, std::string &error)
{
    wrestler_hit = need(sym, "wrestler_hit", error);
    if (!error.empty()) return false;
    return register_leaves(sym, error, {
        {"wres_collis_off", WRES_COLLIS_OFF, leaf_entry<wres_collis_off>},
        {"good_run_hit", GOOD_RUN_HIT, leaf_entry<good_run_hit>},
        {"wrestler_hit", WRESTLER_HIT_A, leaf_entry<wrestler_hit_start>},
    }) && gsp_native_register(WH_R_GRH, 1, leaf_entry<wrestler_hit_after>, "wrestler_hit@after good_run_hit");
}

}  // namespace wwf::native
