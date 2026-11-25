// SELECT.ASM blink_rndper: the select screen's blinking messages. Twice a cycle: the red and the white font palettes
// (pal_getf), the message texts (SUBMES1 / SUBMES2) on one of them switched to the other, then SLEEPK 4 / 7.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t FNT9RED_P = 0xFFD0C370u, FNT9WHT_P = 0xFFD0C330u, OBJLST_A = 0x01000060u, PRCSLP_A = 0xFF818480u;
constexpr uint32_t OPAL = 0x150, OID = 0x190, SUBMES1 = 0x702, SUBMES2 = 0x703;

// One half: the addresses of its blocks.
struct Half {
    uint32_t start, r_red, r_white, lp, cmp, oid, oid2, lpdo, x, wake;
    bool white_to_red;                      // the first half: white texts become red
    uint32_t sleep;
};
constexpr Half H1 = {0xFF972190u, 0xFF9721F0u, 0xFF972260u, 0xFF972290u, 0xFF9722B0u, 0xFF9722F0u, 0xFF972340u,
                     0xFF972370u, 0xFF9723A0u, 0xFF9723E0u, true, 4};
constexpr Half H2 = {0xFF9723E0u, 0xFF972440u, 0xFF9724B0u, 0xFF9724E0u, 0xFF972500u, 0xFF972540u, 0xFF972590u,
                     0xFF9725C0u, 0xFF9725F0u, 0xFF972630u, false, 7};

Probe p_blink("blink_rndper: a message switched");

bool half_at(gsp_t *c, Blocks &blk, const Half &h, uint32_t at)
{
    if (at == h.r_red) goto r_red;
    if (at == h.r_white) goto r_white;
    if (at == h.lp) goto lp;
    if (at == h.cmp) goto cmp;
    if (at == h.oid) goto oid;
    if (at == h.oid2) goto oid2;
    if (at == h.lpdo) goto lpdo;
    if (at == h.x) goto x;
    LEAF_BLK(h.start, 2);
    c->r[A0] = mov(c, FNT9RED_P);
    if (!call_leaf(c, h.r_red, pal_getf_leaf)) return false;
r_red:
    LEAF_BLK(h.r_red, 3);
    c->r[A9] = mov(c, c->r[A0]);
    c->r[A0] = mov(c, FNT9WHT_P);
    if (!call_leaf(c, h.r_white, pal_getf_leaf)) return false;
r_white:
    LEAF_BLK(h.r_white, 1);
    c->r[A14] = mov(c, OBJLST_A);
    for (;;) {
    lp:
        LEAF_BLK(h.lp, 2);
        c->r[A14] = mov_ld(c, c->r[A14], 1);
        if (c->z) break;
    cmp:
        LEAF_BLK(h.cmp, 3);
        c->r[A2] = mov_ld(c, c->r[A14] + OPAL, 0);
        gsp_sub(c, c->r[A2], c->r[h.white_to_red ? A0 : A9], 0);
        if (!c->z) continue;
    oid:
        LEAF_BLK(h.oid, 3);
        c->r[A2] = mov_ld(c, c->r[A14] + OID, 0);
        gsp_sub(c, c->r[A2], SUBMES1, 0);
        if (!c->z) {
        oid2:
            LEAF_BLK(h.oid2, 2);
            gsp_sub(c, c->r[A2], SUBMES2, 0);
            if (!c->z) continue;
        }
        hit(p_blink);
    lpdo:
        LEAF_BLK(h.lpdo, 2);
        gsp_st(c, c->r[A14] + OPAL, 0, c->r[h.white_to_red ? A9 : A0]);
    }
x:
    LEAF_BLK(h.x, 2);
    c->r[A0] = h.sleep;                                             // movk: SLEEPK
    call_original(c, PRCSLP_A, h.wake);
    return false;
}

bool blink_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == H2.wake) {                                            // jruc blink_rndper
        LEAF_BLK(H2.wake, 1);
        return half_at(c, blk, H1, H1.start);
    }
    if (at >= H1.start && at < H2.start) return half_at(c, blk, H1, at);
    return half_at(c, blk, H2, at);
}

template <uint32_t A>
bool blink_entry(gsp_t *c, Blocks &blk)
{
    return blink_at(c, blk, A);
}

}  // namespace

namespace {

// The select screen's player process while that player is not in (__blk261 #enough_money .. #start_waitloop): enough
// credits (CR_STRTP)? "press start" : "insert coins" (civanic on #NAME); then each tick #blink until his PSTATUS bit
// (a10) is set, then into the select itself (the original).
namespace wt {
constexpr uint32_t EM = 0xFF96F5A0u, EM_R = 0xFF96F5D0u, INS_R = 0xFF96F660u, EM3 = 0xFF96F670u, SW = 0xFF96F6F0u,
                   SW_WAKE = 0xFF96F730u, SW_R = 0xFF96F750u, IN = 0xFF96F7A0u, BLINK = 0xFF971040u,
                   CR_STRTP = 0xFF9051F0u, CIVANIC = 0xFF8148D0u, NAME = 0x140, CNTR = 0x2F0, PSTATUS = 0x010F2260u;
}
Probe p_wt("select: player not in yet: a tick"), p_wt_in("select: player in (the original)");
// #blink: every 23 ticks the message object jumps 1000h in x and back (on, off).
bool select_blink(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(wt::BLINK, 4);
    c->r[A0] = mov_ld(c, c->r[A13] + wt::CNTR, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    gsp_st(c, c->r[A13] + wt::CNTR, 0, c->r[A0]);
    if (!is_p(c)) {
        LEAF_BLK(0xFF9710A0u, 5);
        c->r[A0] = 22;                                              // movk
        gsp_st(c, c->r[A13] + wt::CNTR, 0, c->r[A0]);
        c->r[A0] = mov_ld(c, c->r[A8] + 0x90, 0);                   // OXPOS
        c->r[A0] ^= 0x1000;
        c->z = c->r[A0] == 0;
        gsp_st(c, c->r[A8] + 0x90, 0, c->r[A0]);
    }
    LEAF_BLK(0xFF971140u, 1);
    leaf_rets(c);
    return true;
}
bool wait_in_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace wt;
    switch (at) {
    case EM: break;
    case EM_R: goto em_r;
    case INS_R: goto ins_r;
    case SW: goto sw;
    case SW_WAKE: goto sw_wake;
    case SW_R: goto sw_r;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(EM, 1);                                            // #enough_money
        call_original(c, CR_STRTP, EM_R);
        return false;
    em_r:
        LEAF_BLK(EM_R, 1);
        if (c->c) {
            LEAF_BLK(0xFF96F5E0u, 3);
            c->r[A8] = mov_ld(c, c->r[A13] + NAME, 1);
            c->r[A0] = mov(c, 0xFFDBEC90u);                         // WF_INSERT
            call_original(c, CIVANIC, INS_R);
            return false;
        ins_r:
            LEAF_BLK(INS_R, 1);                                     // jruc #start_waitloop
        } else {
            LEAF_BLK(EM3, 3);
            c->r[A8] = mov_ld(c, c->r[A13] + NAME, 1);
            c->r[A0] = mov(c, 0xFFDBED20u);                         // WF_START
            call_original(c, CIVANIC, SW);
            return false;
        }
        for (;;) {
        sw:
            LEAF_BLK(SW, 2);
            c->r[A0] = 1;                                           // SLEEPK 1
            call_original(c, PRCSLP_A, SW_WAKE);
            return false;
        sw_wake:
            hit(p_wt);
            LEAF_BLK(SW_WAKE, 1);
            if (!call_leaf(c, SW_R, select_blink)) return false;
        sw_r:
            LEAF_BLK(SW_R, 3);
            c->r[A14] = mov_ld(c, PSTATUS, 0);
            c->z = !((c->r[A14] >> (c->r[A10] & 31)) & 1);
            if (c->z) break;                                        // jrz #enough_money
            hit(p_wt_in);
            continue_original(c, IN);
            return false;
        }
    }
}
template <uint32_t A>
bool wait_in_entry(gsp_t *c, Blocks &blk) { return wait_in_at(c, blk, A); }

// UTIL.ASM get_start_down: a0 = player -> a0 = his start button newly pressed (bit 0 of switches_down), Z if not.
constexpr uint32_t GET_START_DOWN = 0xFF813DD0u;
bool get_start_down(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET_START_DOWN, 7);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], 0xFF813EA0u, 0);                // start_offs
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] = gsp_add(c, c->r[A0], 0x0105C3C0u, 0);                // switches_down
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] &= 1;
    c->z = c->r[A0] == 0;
    leaf_rets(c);
    return true;
}

// UTIL.ASM get_start_cur: a0 = player -> a0 = his start button held (bit 0), Z if not.
constexpr uint32_t GET_START_CUR = 0xFF813D00u;
bool get_start_cur(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET_START_CUR, 7);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], 0xFF813EA0u, 0);                // start_offs
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] = gsp_add(c, c->r[A0], 0x0105C340u, 0);                // switches_cur
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    c->r[A0] &= 1;
    c->z = c->r[A0] == 0;
    leaf_rets(c);
    return true;
}

// __blk261 #place_cursor: the cursor (HILITE) and its plate (HIPLATE) onto slot a11's position; player 2's cursor
// 2 pixels off when on player 1's slot.
constexpr uint32_t PLACE_CURSOR = 0xFF973020u, HILITE = 0x100, HIPLATE = 0x120;
bool place_cursor(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(PLACE_CURSOR, 12);
    push_regs(c, {A2, A3, A7, A8});
    c->r[A1] = mov(c, c->r[A11]);
    c->r[A1] = gsp_sll(c, c->r[A1], 5);
    c->r[A1] = gsp_add(c, c->r[A1], 0xFF96CD90u, 0);                // crouton_pos_table
    c->r[A2] = mov_ld(c, c->r[A1], 0);
    c->r[A1] += c->fs[0];
    c->r[A3] = mov_ld(c, c->r[A1], 0);
    c->r[A7] = mov_ld(c, c->r[A13] + HILITE, 1);
    c->r[A8] = mov_ld(c, c->r[A13] + HIPLATE, 1);
    gsp_st(c, c->r[A8] + 0x90, 0, c->r[A2]);                        // OXPOS
    gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A3]);                        // OYPOS
    c->r[A10] = mov(c, c->r[A10]);
    if (!c->z) {
        LEAF_BLK(0xFF973150u, 4);
        c->r[A8] = mov_ld(c, 0x01163440u, 1);                       // kp_p1cursor
        c->r[A8] = mov_ld(c, c->r[A8] + 0x60, 0);                   // PA11
        gsp_sub(c, c->r[A11], c->r[A8], 0);
        if (c->z) {
            LEAF_BLK(0xFF9731C0u, 2);
            c->r[A2] = gsp_add(c, c->r[A2], 2, 0);
            c->r[A3] = gsp_add(c, c->r[A3], 2, 0);
        }
    }
    LEAF_BLK(0xFF9731E0u, 4);                                       // #p1
    gsp_st(c, c->r[A7] + 0x90, 0, c->r[A2]);
    gsp_st(c, c->r[A7] + 0xB0, 0, c->r[A3]);
    pop_regs(c, {A8, A7, A3, A2});
    leaf_rets(c);
    return true;
}

// __blk261 #waitloop (not random select): the cursor placed, the highlights flashed (z toggled), SLEEPK 1 (a6, a7 on
// the a12 stack), every 9 ticks a FLASHME process; time out / start + up / a button / the stick: the original.
namespace sl {
constexpr uint32_t WL = 0xFF971300u, R_PLACE = 0xFF971320u, WAKE = 0xFF9714A0u, R_FLASH = 0xFF971600u,
                   NORMZ = 0xFF971620u, NOT_RND = 0xFF971A40u, R_START = 0xFF971AD0u, R_STICK = 0xFF971B20u,
                   BUTTONS = 0xFF971B80u, R_BUT = 0xFF971C10u, NO_CHECK = 0xFF971C40u, R_STICKD = 0xFF971CC0u,
                   BUT_HIT = 0xFF9727F0u, RND_DEST = 0x160, CNTR = 0x2F0, FLASHME = 0xFF80DED0u,
                   GETPRC_A = 0xFF818B80u, RND_DSJ = 0xFF971650u, RND_MOVE = 0xFF971670u;
}
Probe p_sl("select: cursor wait: a tick"), p_sl_go("select: cursor: an input or random select (the original)"),
    p_sl_rnd("select: random select: a tick between the cursor's moves");
bool select_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace sl;
    switch (at) {
    case WL: break;
    case R_PLACE: goto r_place;
    case WAKE: goto wake;
    case R_FLASH: goto r_flash;
    case NORMZ: goto normz;
    case RND_DSJ: goto rnd_dsj;
    case NOT_RND: goto not_rnd;
    case R_START: goto r_start;
    case R_STICK: goto r_stick;
    case BUTTONS: goto buttons;
    case R_BUT: goto r_but;
    case NO_CHECK: goto no_check;
    case R_STICKD: goto r_stickd;
    default: return false;
    }
    for (;;) {
        hit(p_sl);
        LEAF_BLK(WL, 1);
        if (!call_leaf(c, R_PLACE, place_cursor)) return false;
    r_place:
        LEAF_BLK(R_PLACE, 12);
        for (uint32_t o : {HIPLATE, HILITE}) {
            c->r[A8] = mov_ld(c, c->r[A13] + o, 1);
            c->r[A14] = mov_ld(c, c->r[A8] + 0xD0, 0);              // OZPOS
            c->r[A14] ^= 1;
            c->z = c->r[A14] == 0;
            gsp_st(c, c->r[A8] + 0xD0, 0, c->r[A14]);
        }
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A6]);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 6);
        c->r[A7] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A6] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A14] = mov_ld(c, c->r[A13] + CNTR, 0);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        gsp_st(c, c->r[A13] + CNTR, 0, c->r[A14]);
        if (!is_p(c)) {
            LEAF_BLK(0xFF971520u, 7);
            c->r[A14] = 8;                                          // movk
            gsp_st(c, c->r[A13] + CNTR, 0, c->r[A14]);
            push_regs(c, {A6, A7, A9});
            c->r[A9] = mov(c, 0x202);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, FLASHME);
            if (!call_leaf(c, R_FLASH, getprc)) return false;
        r_flash:
            LEAF_BLK(R_FLASH, 1);
            pop_regs(c, {A9, A7, A6});
        }
    normz:
        LEAF_BLK(NORMZ, 2);
        c->r[A14] = mov_ld(c, c->r[A13] + RND_DEST, 0);
        if (!c->n) {
            // random select: a6 ticks (5) between the cursor's random moves; the move itself (a7 counts them, then
            // RND_DEST is gone for) is the original's
        rnd_dsj:
            hit(p_sl_rnd);
            LEAF_BLK(RND_DSJ, 1);
            if (--c->r[A6] != 0) continue;                          // dsj a6,#waitloop
            hit(p_sl_go);
            continue_original(c, RND_MOVE);
            return false;
        }
    not_rnd:
        LEAF_BLK(NOT_RND, 2);
        c->r[A14] = mov_ld(c, 0x01163420u, 0);                      // time_out
        if (!c->z) {
            hit(p_sl_go);
            continue_original(c, BUT_HIT);
            return false;
        }
        LEAF_BLK(0xFF971A90u, 2);
        c->r[A0] = mov(c, c->r[A10]);
        if (!call_leaf(c, R_START, get_start_cur)) return false;
    r_start:
        LEAF_BLK(R_START, 1);
        if (!c->z) {
            LEAF_BLK(0xFF971AE0u, 2);
            c->r[A0] = mov(c, c->r[A10]);
            if (!call_leaf(c, R_STICK, get_stick_val_cur)) return false;
        r_stick:
            LEAF_BLK(R_STICK, 2);
            c->z = !(c->r[A0] & 1);                                 // JOYUP
            if (!c->z) {
                LEAF_BLK(0xFF971B40u, 3);
                c->r[A14] = mov_ld(c, c->r[A9] + 0x40, 0);          // PI_STARTPOS
                gsp_sub(c, c->r[A14], c->r[A11], 0);
                if (c->z) {
                    hit(p_sl_go);
                    continue_original(c, 0xFF971F20u);              // #begin_random_select
                    return false;
                }
            }
        }
    buttons:
        LEAF_BLK(BUTTONS, 2);
        c->r[A14] = mov_ld(c, 0x011634A0u, 0);                      // are_we_waiting_f
        if (!c->n) {
            LEAF_BLK(0xFF971BC0u, 1);
            if (!c->z) goto no_check;
        }
        LEAF_BLK(0xFF971BD0u, 2);                                   // no_worry_about_it
        c->r[A0] = mov(c, c->r[A10]);
        if (!call_leaf(c, R_BUT, get_but_val_down)) return false;
    r_but:
        LEAF_BLK(R_BUT, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) {
            hit(p_sl_go);
            continue_original(c, BUT_HIT);
            return false;
        }
    no_check:
        LEAF_BLK(NO_CHECK, 2);
        c->r[A6] = gsp_sub(c, c->r[A6], 1, 0);
        if (is_p(c)) continue;
        LEAF_BLK(0xFF971C70u, 3);
        c->r[A6] = 0;
        c->z = 1;
        c->r[A0] = mov(c, c->r[A10]);
        if (!call_leaf(c, R_STICKD, get_stick_val_down)) return false;
    r_stickd:
        {
            // btst JOYDN / JOYUP / JOYLFT / JOYRGT: the first set goes to its #stick_ handler (the original)
            static const uint32_t blks[4] = {R_STICKD, 0xFF971CE0u, 0xFF971D00u, 0xFF971D20u};
            static const uint32_t bits[4] = {1, 0, 2, 3};
            static const uint32_t to[4] = {0xFF971D60u, 0xFF971DE0u, 0xFF971E60u, 0xFF971EC0u};
            for (int k = 0; k < 4; k++) {
                LEAF_BLK(blks[k], 2);
                c->z = !((c->r[A0] >> bits[k]) & 1);
                if (!c->z) {
                    hit(p_sl_go);
                    continue_original(c, to[k]);
                    return false;
                }
            }
        }
        LEAF_BLK(0xFF971D40u, 1);                                   // jruc #waitloop
    }
}
template <uint32_t A>
bool select_loop_entry(gsp_t *c, Blocks &blk) { return select_loop_at(c, blk, A); }

// The select screen's main process: waitloop (SLEEPK 1, are_we_waiting_f counts down) until no player is still
// choosing (active_flag, OLD_PSTATUS), then #final_waitloop: 30 ticks (or blow_out), RETP; someone jumping in: back.
namespace mw2 {
constexpr uint32_t WL = 0xFF96C790u, WAKE = 0xFF96C7D0u, NOT = 0xFF96C850u, OLD = 0xFF96C890u, FW = 0xFF96C8F0u,
                   FW_WAKE = 0xFF96C930u, BLOW = 0xFF96C970u, DSJ = 0xFF96C9B0u, OUT = 0xFF96C9C0u,
                   ARE_WAITING = 0x011634A0u, ACTIVE_FLAG = 0x01163430u, OLD_PSTATUS = 0x010F2270u,
                   BLOW_OUT = 0x01163460u;
}
Probe p_mw2("select: main wait: a tick"), p_mw2_final("select: main wait: the final 30 ticks");
bool select_main_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace mw2;
    switch (at) {
    case WL: break;
    case WAKE: goto wake;
    case NOT: goto not_;
    case OLD: goto old;
    case FW: goto fw;
    case FW_WAKE: goto fw_wake;
    case BLOW: goto blow;
    case DSJ: goto dsj;
    case OUT: goto out;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(WL, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        hit(p_mw2);
        LEAF_BLK(WAKE, 2);
        c->r[A14] = mov_ld(c, ARE_WAITING, 0);
        if (!is_le(c)) {
            LEAF_BLK(0xFF96C810u, 2);
            c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
            gsp_st(c, ARE_WAITING, 0, c->r[A14]);
        }
    not_:
        LEAF_BLK(NOT, 2);
        c->r[A14] = mov_ld(c, ACTIVE_FLAG, 0);
        if (!c->z) continue;
    old:
        LEAF_BLK(OLD, 2);
        c->r[A14] = mov_ld(c, OLD_PSTATUS, 0);
        if (!c->z) continue;
        LEAF_BLK(0xFF96C8D0u, 1);
        c->r[A8] = mov(c, 30);
        for (;;) {
        fw:
            LEAF_BLK(FW, 2);
            c->r[A0] = 1;
            call_original(c, PRCSLP_A, FW_WAKE);
            return false;
        fw_wake:
            hit(p_mw2_final);
            LEAF_BLK(FW_WAKE, 2);
            c->r[A14] = mov_ld(c, ACTIVE_FLAG, 0);
            if (!c->z) break;                                       // jrnz waitloop
        blow:
            LEAF_BLK(BLOW, 2);
            c->r[A0] = mov_ld(c, BLOW_OUT, 0);
            if (!c->z) goto out;
        dsj:
            LEAF_BLK(DSJ, 1);
            if (--c->r[A8] == 0) goto out;
        }
    }
out:
    LEAF_BLK(OUT, 2);                                               // RETP
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
        c->r[A7] = OUT + 0x30;                                      // exgpc a7
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool select_main_entry(gsp_t *c, Blocks &blk) { return select_main_at(c, blk, A); }

// are_we_waiting3 / are_we_waiting2 (laid out alike; a10 = side): while this player's high score input runs, wait a
// tick at a time; while a color cycle runs, keep waiting; else do_that_cycle (the original). No input: what follows
// (the original).
namespace aw {
constexpr uint32_t AW3 = 0xFF96ADD0u, AW2 = 0xFF970590u, R1 = 0x80, WAKE = 0xE0, R2 = 0x150, R3 = 0x1E0,
                   R_CYCLE = 0x240, NO_INPUT = 0x270, EXISTP_A = 0xFF819800u, DO_THAT_CYCLE = 0xFF95DEB0u,
                   HI_INPUT_PID = 0x137, CYCPID = 0x110;
}
Probe p_aw("select: are_we_waiting3 / 2: a tick");
template <uint32_t BASE>
bool are_waiting_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace aw;
    switch (at - BASE) {
    case 0: break;
    case R1: goto r1;
    case WAKE: goto wake;
    case R2: goto r2;
    case R3: goto r3;
    case R_CYCLE: goto r_cycle;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(BASE, 4);
        c->r[A0] = mov(c, c->r[A10]);
        c->r[A0] = gsp_add(c, c->r[A0], HI_INPUT_PID, 0);
        c->r[A1] = mov(c, 0xFFFFFFFFu);
        call_original(c, EXISTP_A, BASE + R1);
        return false;
    r1:
        LEAF_BLK(BASE + R1, 1);
        if (c->z) break;
        hit(p_aw);
        LEAF_BLK(BASE + 0x90, 2);
        c->r[A0] = mov(c, 1);                                       // SLEEP 1
        call_original(c, PRCSLP_A, BASE + WAKE);
        return false;
    wake:
        LEAF_BLK(BASE + WAKE, 3);
        c->r[A0] = mov(c, CYCPID);
        c->r[A1] = mov(c, 0xFFFFFFFFu);
        call_original(c, EXISTP_A, BASE + R2);
        return false;
    r2:
        LEAF_BLK(BASE + R2, 1);
        if (!c->z) continue;
        LEAF_BLK(BASE + 0x160, 4);
        c->r[A0] = mov(c, c->r[A10]);
        c->r[A0] = gsp_add(c, c->r[A0], HI_INPUT_PID, 0);
        c->r[A1] = mov(c, 0xFFFFFFFFu);
        call_original(c, EXISTP_A, BASE + R3);
        return false;
    r3:
        LEAF_BLK(BASE + R3, 1);
        if (c->z) break;
        LEAF_BLK(BASE + 0x1F0, 2);
        push_regs(c, {A8, A9, A10});
        call_original(c, DO_THAT_CYCLE, BASE + R_CYCLE);
        return false;
    r_cycle:
        LEAF_BLK(BASE + R_CYCLE, 2);
        pop_regs(c, {A10, A9, A8});
    }
    continue_original(c, BASE + NO_INPUT);
    return false;
}
template <uint32_t B, uint32_t A>
bool are_waiting_entry(gsp_t *c, Blocks &blk) { return are_waiting_at<B>(c, blk, A); }

// HSTD.ASM initials entry (__blk301 #loop): the idle ticks. b5 = the time left (ticks * 5): above 750 nothing shown
// (no_need_for_timer): b5 - 1, SLEEPK 1 (a0, a2, a4-a6 on the a12 stack), no button (get_but_val_down), the stick
// debounce (a11) and repeat (a10) counting down with no new stick: #loop again. Time shown, time up, a button, the
// stick: the original.
namespace hi {
constexpr uint32_t LOOP = 0xFF960060u, NNFT = 0xFF960570u, WAKE = 0xFF960620u, R_BUT = 0xFF9606B0u,
                   STICK = 0xFF960990u, R_STICK = 0xFF960A10u, NO_NEW = 0xFF960AA0u, B1 = 17, B3 = 19, B5 = 21,
                   STICK_F = 0x140;
}
Probe p_hi("initials entry: an idle tick"), p_hi_go("initials entry: timer / input (the original)");
bool hstd_idle_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace hi;
    switch (at) {
    case LOOP: break;
    case NNFT: goto nnft;
    case WAKE: goto wake;
    case R_BUT: goto r_but;
    case STICK: goto stick;
    case R_STICK: goto r_stick;
    case NO_NEW: goto no_new;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(LOOP, 3);
        c->r[B1] = 1;                                               // movk 1,b1
        gsp_sub(c, c->r[B5], 750, 0);
        if (!is_gt(c)) {
            hit(p_hi_go);                                           // the time shown: no scenario covers it yet
            continue_original(c, 0xFF9600A0u);                      // (draft: build/tmp_ai/hstd_timer_draft.cpp.txt)
            return false;
        }
    nnft:
        hit(p_hi);
        LEAF_BLK(NNFT, 2);
        c->r[B5] = gsp_sub(c, c->r[B5], 1, 0);
        if (c->z) {
            hit(p_hi_go);
            continue_original(c, 0xFF961000u);                      // #done2
            return false;
        }
        LEAF_BLK(0xFF9605A0u, 5);
        c->r[A2] = mov(c, c->r[B3]);
        c->r[A0] = mov(c, c->r[B5]);
        for (int r : {A0, A2, A4, A5, A6}) {
            c->r[A12] -= 32;
            gsp_wr(c, c->r[A12], 32, c->r[r]);
        }
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 5);
        for (int r : {A6, A5, A4, A2, A0}) {
            c->r[r] = gsp_rd(c, c->r[A12], 32);
            c->r[A12] += 32;
        }
        c->r[B5] = mov(c, c->r[A0]);
        c->r[B3] = mov(c, c->r[A2]);
        c->r[A0] = mov_ld(c, c->r[A13] + STICK_F, 0);
        if (!call_leaf(c, R_BUT, get_but_val_down)) return false;
    r_but:
        LEAF_BLK(R_BUT, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) {
            hit(p_hi_go);
            continue_original(c, 0xFF9606D0u);
            return false;
        }
    stick:
        LEAF_BLK(STICK, 2);                                         // #stick_check
        c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
        if (is_p(c)) continue;
        LEAF_BLK(0xFF9609C0u, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + STICK_F, 0);
        if (!call_leaf(c, R_STICK, get_stick_val_down)) return false;
    r_stick:
        LEAF_BLK(R_STICK, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) {
            hit(p_hi_go);
            continue_original(c, 0xFF960A30u);
            return false;
        }
    no_new:
        LEAF_BLK(NO_NEW, 2);                                        // #no_new_stick
        c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
        if (c->z) {
            hit(p_hi_go);
            continue_original(c, 0xFF960AD0u);
            return false;
        }
    }
}
template <uint32_t A>
bool hstd_idle_entry(gsp_t *c, Blocks &blk) { return hstd_idle_at(c, blk, A); }

// The select timer's digit process (__blk358 #loop, a10 = the timer process, a11 = the digit shown): each tick,
// unless time is out (KILL_THIS_DIGIT) or the screen is ending (OLD_PSTATUS: #loop0), while the digit has not
// changed: again. A new digit: its image (change_image), shown (obj_on), the clock sound. Time out: hidden, SUCIDE.
namespace dg {
constexpr uint32_t LOOP0 = 0xFF975250u, LOOP = 0xFF975270u, WAKE = 0xFF9752B0u, B3 = 0xFF975310u,
                   B4 = 0xFF975350u, B5 = 0xFF9753A0u, NEW = 0xFF9753D0u, KILL = 0xFF9754E0u,
                   R_IMG = 0xFF975480u, R_ON = 0xFF9754A0u, R_SND = 0xFF9754D0u, R_KILL = 0xFF975500u;
}
Probe p_dg("select timer digit: a tick");
// obj_off: object a8 moved 400h down in y (off the screen).
bool obj_off(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF975B80u, 4);
    c->r[A0] = mov_ld(c, c->r[A8] + 0xB0, 0);                       // OYPOS
    c->r[A0] |= 0x400;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}
// obj_on: object a8 back up 400h in y.
bool obj_on(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF975B00u, 4);
    c->r[A0] = mov_ld(c, c->r[A8] + 0xB0, 0);                       // OYPOS
    c->r[A0] &= ~0x400u;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}
// setup_clock_sound: triple_sound 0Ah.
bool clock_sound(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF977E40u, 2);
    c->r[A0] = mov(c, 0x0A);
    if (!call_leaf(c, 0xFF977E90u, triple_sound)) return false;
    LEAF_BLK(0xFF977E90u, 1);
    leaf_rets(c);
    return true;
}
Probe p_dg_new("select timer digit: a new digit"), p_dg_kill("select timer digit: time out");
bool digit_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace dg;
    switch (at) {
    case LOOP: break;
    case WAKE: goto wake;
    case LOOP0: goto loop0;
    case R_IMG: goto r_img;
    case R_ON: goto r_on;
    case R_SND: goto r_snd;
    case R_KILL: goto r_kill;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(LOOP, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        hit(p_dg);
        LEAF_BLK(WAKE, 2);
        c->r[A0] = mov_ld(c, 0x01163420u, 0);                       // time_out
        if (!c->z) {
            hit(p_dg_kill);
            LEAF_BLK(KILL, 1);                                      // KILL_THIS_DIGIT
            if (!call_leaf(c, R_KILL, obj_off)) return false;
        r_kill:
            LEAF_BLK(R_KILL, 1);
            c->pc = 0xFF8185E0u;                                    // SUCIDE
            return false;
        }
        LEAF_BLK(B3, 2);
        c->r[A0] = mov_ld(c, 0x010F2270u, 0);                       // OLD_PSTATUS
        if (!c->z) {
        loop0:
            LEAF_BLK(LOOP0, 1);                                     // callr obj_off, then #loop
            if (!call_leaf(c, LOOP, obj_off)) return false;
            continue;
        }
        LEAF_BLK(B4, 4);
        c->r[A0] = mov_ld(c, c->r[A10] + 0xA0, 0);                  // PA9
        c->r[A0] = gsp_srl(c, c->r[A0], 6);
        gsp_sub(c, c->r[A11], c->r[A0], 0);
        if (c->z) continue;
        LEAF_BLK(B5, 2);
        gsp_sub(c, c->r[A0], 6, 0);
        if (is_ge(c)) goto loop0;
        hit(p_dg_new);
        LEAF_BLK(NEW, 6);
        c->r[A11] = mov(c, c->r[A0]);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], 0xFF975530u, 0);            // digits_tbl
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A1] = mov_ld(c, c->r[A8] + 0xF0, 0);                   // OCTRL
        if (!call_leaf(c, R_IMG, change_image)) return false;
    r_img:
        LEAF_BLK(R_IMG, 1);
        if (!call_leaf(c, R_ON, obj_on)) return false;
    r_on:
        LEAF_BLK(R_ON, 2);
        c->r[A14] = mov(c, c->r[A11]);
        if (!call_leaf(c, R_SND, clock_sound)) return false;
    r_snd:
        LEAF_BLK(R_SND, 1);                                         // jruc #loop
    }
}
template <uint32_t A>
bool digit_entry(gsp_t *c, Blocks &blk) { return digit_at(c, blk, A); }

// The select timer (__blk358 #waitloop, a8 = PSTATUS when it started, a9 = ticks): a new player (PSTATUS changed) or
// the screen ending: #reset (the original); a9 runs out: time_out = 1, SUCIDE.
namespace tm2 {
constexpr uint32_t WL = 0xFF974F80u, WAKE = 0xFF974FC0u, RESET = 0xFF974F30u;
}
Probe p_tm2("select timer: a tick");
bool sel_timer_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace tm2;
    if (at == WAKE) goto wake;
    for (;;) {
        LEAF_BLK(WL, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        hit(p_tm2);
        LEAF_BLK(WAKE, 3);
        c->r[A14] = mov_ld(c, 0x010F2260u, 0);                      // PSTATUS
        gsp_sub(c, c->r[A8], c->r[A14], 0);
        if (!c->z) {
            continue_original(c, RESET);
            return false;
        }
        LEAF_BLK(0xFF975010u, 1);
        if (--c->r[A9] != 0) continue;                              // dsj a9
        LEAF_BLK(0xFF975020u, 2);
        c->r[A0] = mov_ld(c, 0x010F2270u, 0);                       // OLD_PSTATUS
        if (!c->z) {
            continue_original(c, RESET);
            return false;
        }
        LEAF_BLK(0xFF975060u, 3);
        c->r[A14] = 1;                                              // movk
        gsp_st(c, 0x01163420u, 0, c->r[A14]);                       // time_out
        c->pc = 0xFF8185E0u;                                        // SUCIDE
        return false;
    }
}
template <uint32_t A>
bool sel_timer_entry(gsp_t *c, Blocks &blk) { return sel_timer_at(c, blk, A); }

// UTIL.ASM FLASHME (a8 = object, a9 = color): unless it is flashing already, 2 ticks drawn in the constant color
// (OCONST, M_CONNON), then back to normal (M_WRNONZ); SUCIDE.
namespace fm {
constexpr uint32_t START = 0xFF80DED0u, WAKE = 0xFF80DFB0u, X = 0xFF80E030u;
}
Probe p_fm("FLASHME");
bool flashme_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fm;
    if (at == WAKE) goto wake;
    if (at == X) goto x;
    hit(p_fm);
    LEAF_BLK(START, 2);
    c->r[A0] = mov_ld(c, c->r[A8] + 0x160, 0);                      // OCONST
    if (!c->z) goto x;
    LEAF_BLK(0xFF80DF00u, 7);
    gsp_st(c, c->r[A8] + 0x160, 0, c->r[A9]);
    c->fs[0] = 4;
    c->fe[0] = 0;
    c->r[A0] = 8;                                                   // movk M_CONNON
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A0]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[A0] = 2;                                                   // SLEEPK 2
    call_original(c, PRCSLP_A, WAKE);
    return false;
wake:
    LEAF_BLK(WAKE, 6);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A8] + 0x160, 0, c->r[A0]);
    c->fs[0] = 4;
    c->fe[0] = 0;
    c->r[A0] = 2;                                                   // movk M_WRNONZ
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A0]);
    c->fs[0] = 16;
    c->fe[0] = 1;
x:
    LEAF_BLK(X, 1);
    c->pc = 0xFF8185E0u;                                            // SUCIDE
    return false;
}
template <uint32_t A>
bool flashme_entry(gsp_t *c, Blocks &blk) { return flashme_at(c, blk, A); }

// After a pick (__blk261): #flashloop (the cursor flashes in the constant color, 2 ticks a time, a9 times; the rest:
// the original) and #lp (forever: SLEEPK 1, #place_cursor).
namespace pk {
constexpr uint32_t FL = 0xFF972DA0u, FL_WAKE = 0xFF972E90u, FL_END = 0xFF972EA0u, LP = 0xFF972FB0u,
                   LP_WAKE = 0xFF972FF0u, LP_R = 0xFF973010u;
}
Probe p_pk_flash("select: picked: a flash"), p_pk_lp("select: picked: a tick");
bool picked_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pk;
    switch (at) {
    case FL: goto fl;
    case FL_WAKE: goto fl_wake;
    case LP: goto lp;
    case LP_WAKE: goto lp_wake;
    case LP_R: goto lp_r;
    default: return false;
    }
    for (;;) {
    fl:
        hit(p_pk_flash);
        LEAF_BLK(FL, 7);
        c->r[A14] = mov(c, 0x202);
        gsp_st(c, c->r[A8] + 0x160, 0, c->r[A14]);                  // OCONST
        c->r[A14] = mov_ld(c, c->r[A8] + 0xF0, 0);                  // OCTRL
        c->r[A14] ^= 0x4;                                           // M_CONZER
        c->z = c->r[A14] == 0;
        gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A14]);
        c->r[A0] = 2;                                               // SLEEPK 2
        call_original(c, PRCSLP_A, FL_WAKE);
        return false;
    fl_wake:
        LEAF_BLK(FL_WAKE, 1);
        if (--c->r[A9] == 0) break;
    }
    continue_original(c, FL_END);
    return false;
    for (;;) {
    lp:
        hit(p_pk_lp);
        LEAF_BLK(LP, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, LP_WAKE);
        return false;
    lp_wake:
        LEAF_BLK(LP_WAKE, 1);
        if (!call_leaf(c, LP_R, place_cursor)) return false;
    lp_r:
        LEAF_BLK(LP_R, 1);                                          // jruc #lp
    }
}
template <uint32_t A>
bool picked_entry(gsp_t *c, Blocks &blk) { return picked_at(c, blk, A); }

// SELECT.ASM __blk373 #loop (a player's join / continue countdown; a10 ticks a second, a11 the seconds, a6 the
// credits seen, a7: start counts): each tick SLEEPK 1 (a6, a7 kept on the a12 stack); the player in (PSTATUS) ->
// #buyin; the credits changed -> #coin_loop_reset; start of either player (when a7) -> #start_hit; a button newly
// pressed -> #new_button_press, held -> #old_button_press; a second gone -> #sec_elapsed. Those are the original's;
// GET_CREDITS too (its return is an entry). Every block is an entry.
namespace cl373 {
constexpr uint32_t LOOP = 0xFF9779C0u, R_SLP = 0xFF977A20u, CRED = 0xFF977AB0u, R_CRED = 0xFF977AE0u, A7_CHK = 0xFF977B00u,
                   S1 = 0xFF977B20u, R_S1 = 0xFF977B70u, S2 = 0xFF977B90u, R_S2 = 0xFF977C10u, SKIP = 0xFF977C30u,
                   R_BD = 0xFF977C80u, BC = 0xFF977CA0u, R_BC = 0xFF977CF0u, DSJ = 0xFF977D10u,
                   BUYIN = 0xFF977F20u, COIN_RESET = 0xFF977680u, START_HIT = 0xFF977EF0u, NEW_BTN = 0xFF977EA0u,
                   OLD_BTN = 0xFF977EC0u, SEC = 0xFF977D30u, GET_CREDITS = 0xFF9062B0u, PLAYER = 0x110;
constexpr uint32_t ALL[] = {LOOP, R_SLP, CRED, R_CRED, A7_CHK, S1, R_S1, S2, R_S2, SKIP, R_BD, BC, R_BC, DSJ};
}
Probe p_cl373("select: join countdown: a tick"), p_cl373_out("select: join countdown: an input, credits or a second");
bool join_countdown_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace cl373;
    auto out = [c](uint32_t block) {
        hit(p_cl373_out);
        continue_original(c, block);
        return false;
    };
    switch (at) {
    case LOOP: goto loop;
    case R_SLP: goto r_slp;
    case CRED: goto cred;
    case R_CRED: goto r_cred;
    case A7_CHK: goto a7;
    case S1: goto s1;
    case R_S1: goto r_s1;
    case S2: goto s2;
    case R_S2: goto r_s2;
    case SKIP: goto skip;
    case R_BD: goto r_bd;
    case BC: goto bc;
    case R_BC: goto r_bc;
    case DSJ: goto dsj;
    default: return false;
    }
    for (;;) {
    loop:
        LEAF_BLK(LOOP, 4);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A6]);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->r[A0] = 1;                                               // movk 1,a0: SLEEPK 1
        call_original(c, PRCSLP_A, R_SLP);
        return false;
    r_slp:
        hit(p_cl373);
        LEAF_BLK(R_SLP, 6);
        c->r[A7] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A6] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A14] = mov_ld(c, 0x010F2260u, 0);                      // PSTATUS
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        c->z = !((c->r[A14] >> (c->r[A0] & 31)) & 1);               // btst a0,a14
        if (!c->z) return out(BUYIN);
    cred:
        LEAF_BLK(CRED, 1);
        call_original(c, GET_CREDITS, R_CRED);
        return false;
    r_cred:
        LEAF_BLK(R_CRED, 2);
        gsp_sub(c, c->r[A6], c->r[A0], 0);                          // cmp a0,a6
        if (!c->z) return out(COIN_RESET);
    a7:
        LEAF_BLK(A7_CHK, 2);
        c->r[A7] = mov(c, c->r[A7]);
        if (c->z) goto skip;
    s1:
        LEAF_BLK(S1, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        if (!call_leaf(c, R_S1, get_start_down)) return false;
    r_s1:
        LEAF_BLK(R_S1, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(START_HIT);
    s2:
        LEAF_BLK(S2, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        c->r[A0] ^= 1;                                              // xori 1,a0: the other player
        c->z = c->r[A0] == 0;
        if (!call_leaf(c, R_S2, get_start_down)) return false;
    r_s2:
        LEAF_BLK(R_S2, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(START_HIT);
    skip:
        LEAF_BLK(SKIP, 2);                                          // #skip_start_check
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        if (!call_leaf(c, R_BD, get_but_val_down)) return false;
    r_bd:
        LEAF_BLK(R_BD, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(NEW_BTN);
    bc:
        LEAF_BLK(BC, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        if (!call_leaf(c, R_BC, get_but_val_cur)) return false;
    r_bc:
        LEAF_BLK(R_BC, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(OLD_BTN);
    dsj:
        LEAF_BLK(DSJ, 1);
        if (--c->r[A10] == 0) return out(SEC);                      // dsj a10,#loop
    }
}
template <uint32_t A>
bool join_countdown_entry(gsp_t *c, Blocks &blk) { return join_countdown_at(c, blk, A); }

}  // namespace

bool register_select(const SymbolLookup &sym, std::string &error)
{
    if (sym("blink_rndper") != H1.start || sym("PRCSLP") != PRCSLP_A || sym("OBJLST") != OBJLST_A) {
        error = "SELECT.ASM is not laid out as expected (blink_rndper)";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {H1.start, leaf_entry<blink_entry<H1.start>>},   {H1.r_red, leaf_entry<blink_entry<H1.r_red>>},
        {H1.r_white, leaf_entry<blink_entry<H1.r_white>>}, {H2.start, leaf_entry<blink_entry<H2.start>>},
        {H2.r_red, leaf_entry<blink_entry<H2.r_red>>},   {H2.r_white, leaf_entry<blink_entry<H2.r_white>>},
        {H2.wake, leaf_entry<blink_entry<H2.wake>>},
        {H1.lp, leaf_entry<blink_entry<H1.lp>>},     {H1.cmp, leaf_entry<blink_entry<H1.cmp>>},
        {H1.oid, leaf_entry<blink_entry<H1.oid>>},   {H1.oid2, leaf_entry<blink_entry<H1.oid2>>},
        {H1.lpdo, leaf_entry<blink_entry<H1.lpdo>>}, {H1.x, leaf_entry<blink_entry<H1.x>>},
        {H2.lp, leaf_entry<blink_entry<H2.lp>>},     {H2.cmp, leaf_entry<blink_entry<H2.cmp>>},
        {H2.oid, leaf_entry<blink_entry<H2.oid>>},   {H2.oid2, leaf_entry<blink_entry<H2.oid2>>},
        {H2.lpdo, leaf_entry<blink_entry<H2.lpdo>>}, {H2.x, leaf_entry<blink_entry<H2.x>>},
        {wt::EM, leaf_entry<wait_in_entry<wt::EM>>},
        {wt::EM_R, leaf_entry<wait_in_entry<wt::EM_R>>},
        {wt::INS_R, leaf_entry<wait_in_entry<wt::INS_R>>},
        {wt::SW, leaf_entry<wait_in_entry<wt::SW>>},
        {wt::SW_WAKE, leaf_entry<wait_in_entry<wt::SW_WAKE>>},
        {wt::SW_R, leaf_entry<wait_in_entry<wt::SW_R>>},
        {wt::BLINK, leaf_entry<select_blink>},
        {GET_START_CUR, leaf_entry<get_start_cur>},
        {PLACE_CURSOR, leaf_entry<place_cursor>},
        {sl::WL, leaf_entry<select_loop_entry<sl::WL>>},
        {sl::R_PLACE, leaf_entry<select_loop_entry<sl::R_PLACE>>},
        {sl::WAKE, leaf_entry<select_loop_entry<sl::WAKE>>},
        {sl::R_FLASH, leaf_entry<select_loop_entry<sl::R_FLASH>>},
        {sl::NORMZ, leaf_entry<select_loop_entry<sl::NORMZ>>},
        {sl::RND_DSJ, leaf_entry<select_loop_entry<sl::RND_DSJ>>},
        {sl::NOT_RND, leaf_entry<select_loop_entry<sl::NOT_RND>>},
        {sl::R_START, leaf_entry<select_loop_entry<sl::R_START>>},
        {sl::R_STICK, leaf_entry<select_loop_entry<sl::R_STICK>>},
        {sl::BUTTONS, leaf_entry<select_loop_entry<sl::BUTTONS>>},
        {sl::R_BUT, leaf_entry<select_loop_entry<sl::R_BUT>>},
        {sl::NO_CHECK, leaf_entry<select_loop_entry<sl::NO_CHECK>>},
        {sl::R_STICKD, leaf_entry<select_loop_entry<sl::R_STICKD>>},
        {mw2::WL, leaf_entry<select_main_entry<mw2::WL>>},
        {mw2::WAKE, leaf_entry<select_main_entry<mw2::WAKE>>},
        {mw2::NOT, leaf_entry<select_main_entry<mw2::NOT>>},
        {mw2::OLD, leaf_entry<select_main_entry<mw2::OLD>>},
        {mw2::FW, leaf_entry<select_main_entry<mw2::FW>>},
        {mw2::FW_WAKE, leaf_entry<select_main_entry<mw2::FW_WAKE>>},
        {mw2::BLOW, leaf_entry<select_main_entry<mw2::BLOW>>},
        {mw2::DSJ, leaf_entry<select_main_entry<mw2::DSJ>>},
        {mw2::OUT, leaf_entry<select_main_entry<mw2::OUT>>},
        {aw::AW3, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3>>},
        {aw::AW3 + aw::R1, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3 + aw::R1>>},
        {aw::AW3 + aw::WAKE, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3 + aw::WAKE>>},
        {aw::AW3 + aw::R2, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3 + aw::R2>>},
        {aw::AW3 + aw::R3, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3 + aw::R3>>},
        {aw::AW3 + aw::R_CYCLE, leaf_entry<are_waiting_entry<aw::AW3, aw::AW3 + aw::R_CYCLE>>},
        {aw::AW2, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2>>},
        {aw::AW2 + aw::R1, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2 + aw::R1>>},
        {aw::AW2 + aw::WAKE, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2 + aw::WAKE>>},
        {aw::AW2 + aw::R2, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2 + aw::R2>>},
        {aw::AW2 + aw::R3, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2 + aw::R3>>},
        {aw::AW2 + aw::R_CYCLE, leaf_entry<are_waiting_entry<aw::AW2, aw::AW2 + aw::R_CYCLE>>},
        {hi::LOOP, leaf_entry<hstd_idle_entry<hi::LOOP>>},
        {dg::LOOP, leaf_entry<digit_entry<dg::LOOP>>},
        {dg::WAKE, leaf_entry<digit_entry<dg::WAKE>>},
        {dg::LOOP0, leaf_entry<digit_entry<dg::LOOP0>>},
        {dg::R_IMG, leaf_entry<digit_entry<dg::R_IMG>>},
        {dg::R_ON, leaf_entry<digit_entry<dg::R_ON>>},
        {dg::R_SND, leaf_entry<digit_entry<dg::R_SND>>},
        {dg::R_KILL, leaf_entry<digit_entry<dg::R_KILL>>},
        {0xFF975B80u, leaf_entry<obj_off>},
        {tm2::WL, leaf_entry<sel_timer_entry<tm2::WL>>},
        {fm::START, leaf_entry<flashme_entry<fm::START>>},
        {pk::FL, leaf_entry<picked_entry<pk::FL>>},
        {pk::FL_WAKE, leaf_entry<picked_entry<pk::FL_WAKE>>},
        {pk::LP, leaf_entry<picked_entry<pk::LP>>},
        {pk::LP_WAKE, leaf_entry<picked_entry<pk::LP_WAKE>>},
        {pk::LP_R, leaf_entry<picked_entry<pk::LP_R>>},
        {fm::WAKE, leaf_entry<flashme_entry<fm::WAKE>>},
        {fm::X, leaf_entry<flashme_entry<fm::X>>},
        {tm2::WAKE, leaf_entry<sel_timer_entry<tm2::WAKE>>},
        {hi::NNFT, leaf_entry<hstd_idle_entry<hi::NNFT>>},
        {hi::WAKE, leaf_entry<hstd_idle_entry<hi::WAKE>>},
        {hi::R_BUT, leaf_entry<hstd_idle_entry<hi::R_BUT>>},
        {hi::STICK, leaf_entry<hstd_idle_entry<hi::STICK>>},
        {hi::R_STICK, leaf_entry<hstd_idle_entry<hi::R_STICK>>},
        {hi::NO_NEW, leaf_entry<hstd_idle_entry<hi::NO_NEW>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "blink_rndper (the process, a wake, or a return)")) {
            error = "cannot register native blink_rndper entries";
            return false;
        }
    if (sym("get_start_down") != GET_START_DOWN || sym("__blk370#loop") != cl373::LOOP ||
        sym("__blk370#skip_start_check") != cl373::SKIP || sym("GET_CREDITS") != cl373::GET_CREDITS) {
        error = "SELECT.ASM's join countdown is not laid out as expected";
        return false;
    }
    if (!gsp_native_register(GET_START_DOWN, 1, leaf_entry<get_start_down>, "get_start_down")) {
        error = "cannot register native get_start_down";
        return false;
    }
    using namespace cl373;
    const std::pair<uint32_t, gsp_native_fn> cl_entries[] = {
        {LOOP, leaf_entry<join_countdown_entry<LOOP>>}, {R_SLP, leaf_entry<join_countdown_entry<R_SLP>>},
        {CRED, leaf_entry<join_countdown_entry<CRED>>}, {R_CRED, leaf_entry<join_countdown_entry<R_CRED>>},
        {A7_CHK, leaf_entry<join_countdown_entry<A7_CHK>>},     {S1, leaf_entry<join_countdown_entry<S1>>},
        {R_S1, leaf_entry<join_countdown_entry<R_S1>>}, {S2, leaf_entry<join_countdown_entry<S2>>},
        {R_S2, leaf_entry<join_countdown_entry<R_S2>>}, {SKIP, leaf_entry<join_countdown_entry<SKIP>>},
        {R_BD, leaf_entry<join_countdown_entry<R_BD>>}, {BC, leaf_entry<join_countdown_entry<BC>>},
        {R_BC, leaf_entry<join_countdown_entry<R_BC>>}, {DSJ, leaf_entry<join_countdown_entry<DSJ>>},
    };
    for (const auto &[addr, fn] : cl_entries)
        if (!gsp_native_register(addr, 1, fn, "select: join countdown (__blk373 #loop)")) {
            error = "cannot register native join countdown";
            return false;
        }
    return true;
}

}  // namespace wwf::native
