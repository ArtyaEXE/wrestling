// LIFEBAR.ASM: messages sliding in and out (a tick at a time, each object 1/8 of the way to its x).
//  - MOVE_THIS_PART (object a8's x += a0), MOVE_BARS (a8, a9, a10, a11: the objects there, a0 = the target x),
//    MOVE_THIS (one object a8 toward a0);
//  - the MOVE_IT_ON / MOVE_IT_OFF / MOVE_END_ON loops (a3 ticks on the a12 stack, SLEEPK 1); what follows each
//    (the pause, the objects deleted, RETP): the original.
#include "native/native.h"
#include "game/palette.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t MOVE_THIS_PART = 0xFF99CF50u, MOVE_BARS = 0xFF99CE00u, MOVE_THIS = 0xFF99E860u,
                   PRCSLP_A = 0xFF818480u;
constexpr uint32_t ON = 0xFF99CAA0u, ON_R = 0xFF99CAE0u, ON_WAKE = 0xFF99CB30u, ON_END = 0xFF99CB50u;
constexpr uint32_t OFF = 0xFF99CBC0u, OFF_R = 0xFF99CC10u, OFF_WAKE = 0xFF99CC60u, OFF_END = 0xFF99CC80u;
constexpr uint32_t END_ON = 0xFF99E680u, END_WAKE = 0xFF99E810u, END_END = 0xFF99E830u;
constexpr uint32_t OXVAL = 0x80;

Probe p_mv_on("MOVE_IT_ON: a tick"), p_mv_off("MOVE_IT_OFF: a tick"), p_mv_end("MOVE_END_ON: a tick");

// callr MOVE_THIS_PART from `ret`.
bool move_this_part(gsp_t *c, Blocks &blk, uint32_t ret)
{
    gsp_push(c, ret);
    LEAF_BLK(MOVE_THIS_PART, 4);
    c->r[A2] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A2]);
    leaf_rets(c);
    return true;
}
// callr MOVE_THIS from `ret`.
bool move_this(gsp_t *c, Blocks &blk, uint32_t ret)
{
    gsp_push(c, ret);
    LEAF_BLK(MOVE_THIS, 4);
    c->r[A1] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_sra(c, c->r[A0], 3);
    LEAF_BLK(MOVE_THIS_PART, 4);                                    // jruc MOVE_THIS_PART
    c->r[A2] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A2]);
    leaf_rets(c);
    return true;
}
// callr MOVE_BARS from `ret`.
bool move_bars(gsp_t *c, Blocks &blk, uint32_t ret)
{
    gsp_push(c, ret);
    LEAF_BLK(MOVE_BARS, 5);
    push_l(c, c->r[A8]);
    c->r[A1] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_sra(c, c->r[A0], 3);
    if (!move_this_part(c, blk, 0xFF99CE70u)) return false;
    LEAF_BLK(0xFF99CE70u, 2);
    c->r[A8] = mov(c, c->r[A9]);
    if (!c->z) {
        LEAF_BLK(0xFF99CE90u, 1);
        if (!move_this_part(c, blk, 0xFF99CEB0u)) return false;
        LEAF_BLK(0xFF99CEB0u, 2);
        c->r[A8] = mov(c, c->r[A10]);
        if (!c->z) {
            LEAF_BLK(0xFF99CED0u, 1);
            if (!move_this_part(c, blk, 0xFF99CEF0u)) return false;
        }
        LEAF_BLK(0xFF99CEF0u, 2);                                   // NO_A10_PART
        c->r[A8] = mov(c, c->r[A11]);
        if (!c->z) {
            LEAF_BLK(0xFF99CF10u, 1);
            if (!move_this_part(c, blk, 0xFF99CF30u)) return false;
        }
    }
    LEAF_BLK(0xFF99CF30u, 2);                                       // NO_A11_PART
    c->r[A8] = pop_l(c);
    leaf_rets(c);
    return true;
}

// SLEEPK 1 with a3 kept on the a12 stack, then (at the wake) a3 back: "move a3,-*a12,1 / movk 1,a0 / calla PRCSLP".
bool sleep_a3(gsp_t *c, uint32_t wake)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A3]);
    c->r[A0] = 1;
    call_original(c, PRCSLP_A, wake);
    return false;
}
// The wake block: a3 back, dsjs a3. True: again.
bool wake_a3(gsp_t *c)
{
    c->r[A3] = mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    return --c->r[A3] != 0;
}

constexpr uint32_t ON_END_WAKE = 0xFF99CBA0u;
bool move_off_at(gsp_t *c, Blocks &blk, uint32_t at);
bool move_on_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == ON_WAKE) goto wake;
    if (at == ON_END) goto end;
    if (at == ON_END_WAKE) goto end_wake;
    for (;;) {
        hit(p_mv_on);
        LEAF_BLK(ON, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x200, 1);                 // PDATA+100H
        if (!move_bars(c, blk, ON_R)) return false;
        LEAF_BLK(ON_R, 3);
        return sleep_a3(c, ON_WAKE);
    wake:
        LEAF_BLK(ON_WAKE, 2);
        if (!wake_a3(c)) break;
    }
end:
    LEAF_BLK(ON_END, 2);                                            // SLEEP 50
    c->r[A0] = mov(c, 50);
    call_original(c, PRCSLP_A, ON_END_WAKE);
    return false;
end_wake:
    LEAF_BLK(ON_END_WAKE, 1);
    c->r[A3] = mov(c, 0x18);                                        // ZIP_SPEED, then MOVE_IT_OFF
    return move_off_at(c, blk, OFF);
}
bool move_off_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == OFF_WAKE) goto wake;
    for (;;) {
        hit(p_mv_off);
        LEAF_BLK(OFF, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x220, 1);                 // PDATA+120H
        c->r[A0] = gsp_sla(c, c->r[A0], 1);
        if (!move_bars(c, blk, OFF_R)) return false;
        LEAF_BLK(OFF_R, 3);
        return sleep_a3(c, OFF_WAKE);
    wake:
        LEAF_BLK(OFF_WAKE, 2);
        if (!wake_a3(c)) break;
    }
    continue_original(c, OFF_END);
    return false;
}
bool move_end_on_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == END_WAKE) goto wake;
    for (;;) {
        hit(p_mv_end);
        LEAF_BLK(END_ON, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x240, 1);                 // PDATA+140H
        if (!c->z) {
            LEAF_BLK(0xFF99E6B0u, 3);
            push_l(c, c->r[A8]);
            c->r[A8] = mov(c, c->r[A10]);
            if (!move_this(c, blk, 0xFF99E6F0u)) return false;
            LEAF_BLK(0xFF99E6F0u, 1);
            c->r[A8] = pop_l(c);
        }
        LEAF_BLK(0xFF99E700u, 2);                                   // NOTHING_IN_A10
        c->r[A0] = mov_ld(c, c->r[A13] + 0x200, 1);
        if (!c->z) {
            LEAF_BLK(0xFF99E730u, 3);
            push_l(c, c->r[A8]);
            c->r[A8] = mov(c, c->r[A9]);
            if (!move_this(c, blk, 0xFF99E770u)) return false;
            LEAF_BLK(0xFF99E770u, 1);
            c->r[A8] = pop_l(c);
        }
        LEAF_BLK(0xFF99E780u, 2);                                   // NOTHING_IN_A9
        c->r[A0] = mov_ld(c, c->r[A13] + 0x220, 1);
        if (!move_this(c, blk, 0xFF99E7C0u)) return false;
        LEAF_BLK(0xFF99E7C0u, 3);
        return sleep_a3(c, END_WAKE);
    wake:
        LEAF_BLK(END_WAKE, 2);
        if (!wake_a3(c)) break;
    }
    continue_original(c, END_END);
    return false;
}

// The round number zipping in (LOOP_ROUNDS_ON: 20 ticks toward y 190) and out (LOOP_ROUNDS_OFF: toward 300), a8 / a9
// the two objects, each tick 1/8 of the way (ZIP_ROUNDS_ON). What comes after each loop (the wait for a button,
// the objects deleted): the original.
constexpr uint32_t R_ON = 0xFF998FC0u, R_ON_R = 0xFF999010u, R_ON_WAKE = 0xFF999050u, R_ON_END = 0xFF999060u;
constexpr uint32_t R_OFF = 0xFF9990F0u, R_OFF_R = 0xFF999140u, R_OFF_WAKE = 0xFF999180u, R_OFF_END = 0xFF999190u;
constexpr uint32_t ZIP_ROUNDS_ON = 0xFF999230u, OYVAL = 0xA0;
Probe p_rounds("LOOP_ROUNDS_ON / OFF: a tick");
bool zip_rounds_on(gsp_t *c, Blocks &blk, uint32_t ret)
{
    gsp_push(c, ret);
    LEAF_BLK(ZIP_ROUNDS_ON, 10);
    c->r[A1] = mov_ld(c, c->r[A8] + OYVAL, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_sra(c, c->r[A0], 3);
    c->r[A2] = mov_ld(c, c->r[A8] + OYVAL, 1);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A2]);
    c->r[A2] = mov_ld(c, c->r[A9] + OYVAL, 1);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
    gsp_st(c, c->r[A9] + OYVAL, 1, c->r[A2]);
    leaf_rets(c);
    return true;
}
constexpr uint32_t R_BETWEEN_RET = 0xFF9990E0u, WAIT_ON_BUTN = 0xFF8D9770u;
bool rounds_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    const bool on = at == R_ON || at == R_ON_WAKE || at == R_ON_END;
    const uint32_t top = on ? R_ON : R_OFF, r = on ? R_ON_R : R_OFF_R, wake = on ? R_ON_WAKE : R_OFF_WAKE;
    if (at == wake) goto w;
    if (at == R_ON_END) goto on_end;
    if (at == R_BETWEEN_RET) {                                      // back from wait_on_butn: movk 20,a10
        LEAF_BLK(R_BETWEEN_RET, 1);
        c->r[A10] = 20;
    }
    for (;;) {
        hit(p_rounds);
        LEAF_BLK(top, 2);
        c->r[A0] = mov(c, on ? 0x00BE0000u : 0x012C0000u);
        if (!zip_rounds_on(c, blk, r)) return false;
        LEAF_BLK(r, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, wake);
        return false;
    w:
        LEAF_BLK(wake, 1);
        if (--c->r[A10] == 0) break;                                // dsjs a10
    }
    if (!on) {
        continue_original(c, R_OFF_END);
        return false;
    }
on_end:
    LEAF_BLK(R_ON_END, 5);                                          // movk 20,a10 / JSRP wait_on_butn
    c->r[A10] = 20;
    c->r[A7] = gsp_add(c, 0xFF999080u, 0x60, 0);                    // getpc a7 / addi 060h,a7
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A7]);
    c->pc = WAIT_ON_BUTN;
    return false;
}
template <uint32_t A>
bool rounds_entry(gsp_t *c, Blocks &blk) { return rounds_at(c, blk, A); }

// The "danger" message's #lp (a10 = the player, a8 = the message): 20 times, while neither he nor his closest
// opponent is dead: SLEEPK 7, red, SLEEPK 4, white. Then (or at a death) DELOBJA8 and DIE.
constexpr uint32_t DG_LP = 0xFF993250u, DG_W1 = 0xFF993400u, DG_P1 = 0xFF993460u, DG_W2 = 0xFF9934C0u,
                   DG_P2 = 0xFF993520u, DG_DEL = 0xFF993560u, DG_DIE = 0xFF993590u, PROCESS_PTRS = 0x010F2A60u,
                   DELOBJA8_A = 0xFF803650u, SUCIDE_A = 0xFF8185E0u;
Probe p_danger("danger message: a flash");
bool danger_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DG_LP: break;
    case DG_W1: goto w1;
    case DG_P1: goto p1;
    case DG_W2: goto w2;
    case DG_P2: goto p2;
    case DG_DIE: goto die;
    default: return false;
    }
    for (;;) {
        hit(p_danger);
        LEAF_BLK(DG_LP, 11);
        c->r[A0] = mov(c, c->r[A10]);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], PROCESS_PTRS, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A14] = mov_ld(c, c->r[A0] + 0x3A0, 0);                 // CLOSEST_NUM
        c->r[A14] = gsp_sll(c, c->r[A14], 5);
        c->r[A14] = gsp_add(c, c->r[A14], PROCESS_PTRS, 0);
        c->r[A14] = mov_ld(c, c->r[A14], 1);
        c->r[A14] = mov_ld(c, c->r[A14] + 0x5C0, 0);                // PLYRMODE
        gsp_sub(c, c->r[A14], 9, 0);                                // MODE_DEAD
        if (c->z) break;
        LEAF_BLK(0xFF993370u, 3);
        c->r[A0] = mov_ld(c, c->r[A0] + 0x5C0, 0);
        gsp_sub(c, c->r[A0], 9, 0);
        if (c->z) break;
        LEAF_BLK(0xFF9933C0u, 2);
        c->r[A0] = 7;                                               // SLEEPK 7
        call_original(c, PRCSLP_A, DG_W1);
        return false;
    w1:
        LEAF_BLK(DG_W1, 2);
        c->r[A0] = mov(c, 0xFFD0C4F0u);                             // WSF_R_P
        if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
    p1:
        LEAF_BLK(DG_P1, 3);
        gsp_st(c, c->r[A8] + 0x150, 0, c->r[A0]);                   // OPAL
        c->r[A0] = 4;                                               // SLEEPK 4
        call_original(c, PRCSLP_A, DG_W2);
        return false;
    w2:
        LEAF_BLK(DG_W2, 2);
        c->r[A0] = mov(c, 0xFFD0C470u);                             // WSF_W_P
        if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
    p2:
        LEAF_BLK(DG_P2, 2);
        gsp_st(c, c->r[A8] + 0x150, 0, c->r[A0]);
        if (--c->r[A9] == 0) break;                                 // dsj a9
    }
    LEAF_BLK(DG_DEL, 1);                                            // #deldie
    call_original(c, DELOBJA8_A, DG_DIE);
    return false;
die:
    LEAF_BLK(DG_DIE, 1);
    c->pc = SUCIDE_A;
    return false;
}
template <uint32_t A>
bool danger_entry(gsp_t *c, Blocks &blk) { return danger_at(c, blk, A); }

// The match title's #onscr_loop (32 ticks toward x 200) and #offscr_loop (22 ticks toward -336): SLEEPK 1, then
// every object on ram_lst 1/8 of the way (#set_x: the first one's distance). What follows: the original.
constexpr uint32_t T_ON = 0xFF995190u, T_ON_WAKE = 0xFF9951D0u, T_ON_R = 0xFF995220u, T_ON_END = 0xFF995230u;
constexpr uint32_t T_OFF = 0xFF995540u, T_OFF_WAKE = 0xFF995580u, T_OFF_R = 0xFF9955D0u, T_OFF_END = 0xFF9955E0u;
constexpr uint32_t SET_X_RAM = 0xFF999320u, RAM_LST = 0x01163940u;
Probe p_title("match title: a tick");
bool set_x_ram(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SET_X_RAM, 5);
    c->r[A11] = mov(c, RAM_LST);
    c->r[A8] = mov_ld(c, c->r[A11], 1);
    c->r[A1] = mov_ld(c, c->r[A8] + OXVAL, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_sra(c, c->r[A0], 3);
    for (;;) {
        LEAF_BLK(0xFF9993A0u, 2);                                   // #lp5
        c->r[A8] = mov_ld(c, c->r[A11], 1);
        c->r[A11] += c->fs[1];
        if (c->z) break;
        LEAF_BLK(0xFF9993C0u, 4);
        c->r[A2] = mov_ld(c, c->r[A8] + OXVAL, 1);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
        gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A2]);
    }
    LEAF_BLK(0xFF999420u, 1);                                       // #x4
    leaf_rets(c);
    return true;
}
bool title_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    const bool on = at == T_ON || at == T_ON_WAKE || at == T_ON_R;
    const uint32_t top = on ? T_ON : T_OFF, wake = on ? T_ON_WAKE : T_OFF_WAKE, r = on ? T_ON_R : T_OFF_R;
    if (at == wake) goto w;
    if (at == r) goto back;
    for (;;) {
        LEAF_BLK(top, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, wake);
        return false;
    w:
        hit(p_title);
        LEAF_BLK(wake, 2);
        c->r[A0] = mov(c, on ? 0x00C80000u : 0xFEB00000u);
        if (!call_leaf(c, r, set_x_ram)) return false;
    back:
        LEAF_BLK(r, 1);
        if (--c->r[A10] == 0) break;                                // dsj a10
    }
    continue_original(c, on ? T_ON_END : T_OFF_END);
    return false;
}
template <uint32_t A>
bool title_entry(gsp_t *c, Blocks &blk) { return title_at(c, blk, A); }

// FLASH_COMBO (a8 = the "combo" message): the combo palette, unflipped; then DO_COMBO_FLASH_AGAIN forever: the
// flash animation set up behind it (setup_back_anim), played (JSRP ANIM_CROWD), 20 ticks, again.
constexpr uint32_t FLASH_COMBO = 0xFF98CB40u, FC_R_PAL = 0xFF98CBA0u, FC_AGAIN = 0xFF98CC30u, FC_R_SETUP = 0xFF98CC90u,
                   FC_R_ANIM = 0xFF98CD00u, FC_WAKE = 0xFF98CD40u, SETUP_BACK_ANIM = 0xFF9B1210u,
                   ANIM_CROWD_A = 0xFF9B16A0u, COMBO_FLASH_ANIM = 0xFF98CE10u;
Probe p_fc("DO_COMBO_FLASH_AGAIN: a flash");
bool combo_flash_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case FLASH_COMBO: break;
    case FC_R_PAL: goto r_pal;
    case FC_AGAIN: goto again;
    case FC_R_SETUP: goto r_setup;
    case FC_R_ANIM: goto r_anim;
    case FC_WAKE: goto wake;
    default: return false;
    }
    LEAF_BLK(FLASH_COMBO, 2);
    c->r[A0] = mov(c, 0xFFD20F10u);                                 // COMBO_P
    if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
r_pal:
    LEAF_BLK(FC_R_PAL, 4);
    gsp_st(c, c->r[A8] + 0x150, 0, c->r[A0]);                       // OPAL
    c->r[A1] = mov_ld(c, c->r[A8] + 0xF0, 0);                       // OCTRL
    c->r[A1] &= ~0x10u;                                             // M_FLIPH
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A1]);
    for (;;) {
    again:
        hit(p_fc);
        LEAF_BLK(FC_AGAIN, 2);
        c->r[A1] = mov(c, COMBO_FLASH_ANIM);
        call_original(c, SETUP_BACK_ANIM, FC_R_SETUP);
        return false;
    r_setup:
        LEAF_BLK(FC_R_SETUP, 4);                                    // JSRP ANIM_CROWD
        c->r[A7] = gsp_add(c, 0xFF98CCA0u, 0x60, 0);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->pc = ANIM_CROWD_A;
        return false;
    r_anim:
        LEAF_BLK(FC_R_ANIM, 2);
        c->r[A0] = 20;                                              // SLEEPK 20
        call_original(c, PRCSLP_A, FC_WAKE);
        return false;
    wake:
        LEAF_BLK(FC_WAKE, 1);                                       // jruc DO_COMBO_FLASH_AGAIN
    }
}
template <uint32_t A>
bool combo_flash_entry(gsp_t *c, Blocks &blk) { return combo_flash_at(c, blk, A); }

// blink_font (the match title): 20 times red (WSF_R_P), 4 ticks, white (WSF_W_P), 7 ticks; the palette goes on every
// SUBMES1 object of ram_lst. Every block is an entry.
namespace bf {
constexpr uint32_t START = 0xFF9959A0u, W0 = 0xFF9959E0u, TOP = 0xFF995A00u, R_PAL1 = 0xFF995A60u, LP3 = 0xFF995A90u,
                   LP3B = 0xFF995AB0u, LP3C = 0xFF995B00u, X2 = 0xFF995B30u, W2 = 0xFF995B70u, R_PAL2 = 0xFF995BD0u,
                   LP4 = 0xFF995C00u, LP4B = 0xFF995C20u, LP4C = 0xFF995C70u, X3 = 0xFF995CA0u, W3 = 0xFF995CE0u,
                   DIE = 0xFF995D00u, SUBMES1 = 0x702;
}  // namespace bf
Probe p_bf("blink_font: a blink");
// The palette a0 onto every SUBMES1 object of ram_lst, from `at` (the loop top, its OID test, or the store).
bool bf_paint(gsp_t *c, Blocks &blk, uint32_t lp, uint32_t at)
{
    if (at == lp + 0x20) goto test;
    if (at == lp + 0x70) goto store;
    for (;;) {
        LEAF_BLK(lp, 2);
        c->r[A8] = mov_ld(c, c->r[A11], 1);
        c->r[A11] += c->fs[1];
        if (c->z) return true;
    test:
        LEAF_BLK(lp + 0x20, 3);
        c->r[A14] = mov_ld(c, c->r[A8] + 0x190, 0);                 // OID
        gsp_sub(c, c->r[A14], bf::SUBMES1, 0);
        if (!c->z) continue;
    store:
        LEAF_BLK(lp + 0x70, 2);
        gsp_st(c, c->r[A8] + 0x150, 0, c->r[A0]);                   // OPAL
    }
}
bool blink_font_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace bf;
    switch (at) {
    case START: break;
    case W0: goto w0;
    case TOP: goto top;
    case R_PAL1: goto r_pal1;
    case LP3: case LP3B: case LP3C: goto lp3;
    case X2: goto x2;
    case W2: goto w2;
    case R_PAL2: goto r_pal2;
    case LP4: case LP4B: case LP4C: goto lp4;
    case X3: goto x3;
    case W3: goto w3;
    case DIE: goto die;
    default: return false;
    }
    LEAF_BLK(START, 2);
    c->r[A0] = 2;                                                   // SLEEPK 2
    call_original(c, PRCSLP_A, W0);
    return false;
w0:
    LEAF_BLK(W0, 1);
    c->r[A10] = mov(c, 20);
    for (;;) {
    top:
        hit(p_bf);
        LEAF_BLK(TOP, 2);
        c->r[A0] = mov(c, 0xFFD0C4F0u);                             // WSF_R_P
        if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
    r_pal1:
        LEAF_BLK(R_PAL1, 1);
        c->r[A11] = mov(c, RAM_LST);
        at = LP3;
    lp3:
        if (!bf_paint(c, blk, LP3, at)) return false;
    x2:
        LEAF_BLK(X2, 2);
        c->r[A0] = 4;                                               // SLEEPK 4
        call_original(c, PRCSLP_A, W2);
        return false;
    w2:
        LEAF_BLK(W2, 2);
        c->r[A0] = mov(c, 0xFFD0C470u);                             // WSF_W_P
        if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
    r_pal2:
        LEAF_BLK(R_PAL2, 1);
        c->r[A11] = mov(c, RAM_LST);
        at = LP4;
    lp4:
        if (!bf_paint(c, blk, LP4, at)) return false;
    x3:
        LEAF_BLK(X3, 2);
        c->r[A0] = 7;                                               // SLEEPK 7
        call_original(c, PRCSLP_A, W3);
        return false;
    w3:
        LEAF_BLK(W3, 1);
        if (--c->r[A10] == 0) break;                                // dsj a10,#top
    }
die:
    LEAF_BLK(DIE, 1);
    c->pc = SUCIDE_A;
    return false;
}
template <uint32_t A>
bool blink_font_entry(gsp_t *c, Blocks &blk) { return blink_font_at(c, blk, A); }

// The meter watcher's #loop (a10 = player, a11 = the opponent the meter shows): every 10 ticks (SLOOP), if his closest
// opponent changed and the shown one is dead or LATENCY ticks passed since the last rewire: #rewire (rewire_meter:
// the original). Otherwise #no: sleep again.
namespace mw {
constexpr uint32_t LOOP = 0xFF98E110u, R1 = 0xFF98E150u, B2 = 0xFF98E1A0u, R2 = 0xFF98E1E0u, B3 = 0xFF98E230u,
                   REWIRE = 0xFF98E2D0u, NO = 0xFF98E410u, PRCLSP_A = 0xFF818490u, PCNT_A = 0x010F22A0u,
                   LAST_REWIRE = 0x011640C0u;
}
Probe p_mw("meter watcher: a check"), p_mw_rewire("meter watcher: rewire (the original)");
bool meter_watch_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace mw;
    switch (at) {
    case LOOP: break;
    case R1: goto r1;
    case B2: goto b2;
    case R2: goto r2;
    case B3: goto b3;
    case NO: goto no;
    default: return false;
    }
    hit(p_mw);
    LEAF_BLK(LOOP, 2);
    c->r[A1] = mov(c, c->r[A10]);
    if (!call_leaf(c, R1, get_process_ptr)) return false;
r1:
    LEAF_BLK(R1, 4);
    c->r[A6] = mov(c, c->r[A0]);
    c->r[A1] = mov_ld(c, c->r[A6] + 0x3A0, 0);                      // CLOSEST_NUM
    gsp_sub(c, c->r[A1], c->r[A11], 0);
    if (c->z) goto no;
b2:
    LEAF_BLK(B2, 2);
    c->r[A1] = mov(c, c->r[A11]);
    if (!call_leaf(c, R2, get_process_ptr)) return false;
r2:
    LEAF_BLK(R2, 3);
    c->r[A14] = mov_ld(c, c->r[A0] + 0x5C0, 0);                     // PLYRMODE
    gsp_sub(c, c->r[A14], 9, 0);                                    // MODE_DEAD
    if (c->z) goto rewire;
b3:
    LEAF_BLK(B3, 5);
    c->r[A0] = mov_ld(c, PCNT_A, 1);
    c->r[A1] = mov_ld(c, LAST_REWIRE, 1);
    c->r[A1] = gsp_add(c, c->r[A1], 0x1A, 0);                       // LATENCY
    gsp_sub(c, c->r[A0], c->r[A1], 0);
    if (is_le(c)) goto no;
rewire:
    hit(p_mw_rewire);
    continue_original(c, REWIRE);
    return false;
no:
    LEAF_BLK(NO, 3);
    c->r[A0] = 10;                                                  // movk
    c->r[A7] = mov(c, LOOP);
    c->pc = PRCLSP_A;                                               // jauc PRCLSP
    return false;
}
template <uint32_t A>
bool meter_watch_entry(gsp_t *c, Blocks &blk) { return meter_watch_at(c, blk, A); }

template <uint32_t A>
bool on_entry(gsp_t *c, Blocks &blk) { return move_on_at(c, blk, A); }
template <uint32_t A>
bool off_entry(gsp_t *c, Blocks &blk) { return move_off_at(c, blk, A); }
template <uint32_t A>
bool end_entry(gsp_t *c, Blocks &blk) { return move_end_on_at(c, blk, A); }

}  // namespace

bool register_movers(const SymbolLookup &sym, std::string &error)
{
    game::bind_palette_allocation({sym, error});
    if (!error.empty()) return false;
    const std::pair<const char *, uint32_t> syms[] = {
        {"MOVE_THIS_PART", MOVE_THIS_PART}, {"MOVE_BARS", MOVE_BARS}, {"MOVE_THIS", MOVE_THIS}, {"MOVE_IT_ON", ON},
        {"MOVE_IT_OFF", OFF}, {"MOVE_END_ON", END_ON}, {"PRCSLP", PRCSLP_A},
        {"LOOP_ROUNDS_ON", R_ON}, {"LOOP_ROUNDS_OFF", R_OFF}, {"ZIP_ROUNDS_ON", ZIP_ROUNDS_ON}, {"DELOBJA8", DELOBJA8_A},
        {"SUCIDE", SUCIDE_A}, {"process_ptrs", PROCESS_PTRS}, {"ram_lst", RAM_LST}, {"blink_font", bf::START},
        {"FLASH_COMBO", FLASH_COMBO}, {"DO_COMBO_FLASH_AGAIN", FC_AGAIN}, {"setup_back_anim", SETUP_BACK_ANIM},
        {"ANIM_CROWD", ANIM_CROWD_A}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("LIFEBAR.ASM (movers) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {ON, leaf_entry<on_entry<ON>>},           {ON_WAKE, leaf_entry<on_entry<ON_WAKE>>},
        {ON_END, leaf_entry<on_entry<ON_END>>},   {ON_END_WAKE, leaf_entry<on_entry<ON_END_WAKE>>},
        {OFF, leaf_entry<off_entry<OFF>>},        {OFF_WAKE, leaf_entry<off_entry<OFF_WAKE>>},
        {END_ON, leaf_entry<end_entry<END_ON>>},  {END_WAKE, leaf_entry<end_entry<END_WAKE>>},
        {R_ON, leaf_entry<rounds_entry<R_ON>>},   {R_ON_WAKE, leaf_entry<rounds_entry<R_ON_WAKE>>},
        {R_OFF, leaf_entry<rounds_entry<R_OFF>>}, {R_OFF_WAKE, leaf_entry<rounds_entry<R_OFF_WAKE>>},
        {R_ON_END, leaf_entry<rounds_entry<R_ON_END>>}, {R_BETWEEN_RET, leaf_entry<rounds_entry<R_BETWEEN_RET>>},
        {DG_LP, leaf_entry<danger_entry<DG_LP>>}, {DG_W1, leaf_entry<danger_entry<DG_W1>>},
        {DG_P1, leaf_entry<danger_entry<DG_P1>>}, {DG_W2, leaf_entry<danger_entry<DG_W2>>},
        {DG_P2, leaf_entry<danger_entry<DG_P2>>}, {DG_DIE, leaf_entry<danger_entry<DG_DIE>>},
        {T_ON, leaf_entry<title_entry<T_ON>>},    {T_ON_WAKE, leaf_entry<title_entry<T_ON_WAKE>>},
        {T_ON_R, leaf_entry<title_entry<T_ON_R>>}, {T_OFF, leaf_entry<title_entry<T_OFF>>},
        {T_OFF_WAKE, leaf_entry<title_entry<T_OFF_WAKE>>}, {T_OFF_R, leaf_entry<title_entry<T_OFF_R>>},
        {SET_X_RAM, leaf_entry<set_x_ram>},
        {mw::LOOP, leaf_entry<meter_watch_entry<mw::LOOP>>}, {mw::R1, leaf_entry<meter_watch_entry<mw::R1>>},
        {mw::B2, leaf_entry<meter_watch_entry<mw::B2>>}, {mw::R2, leaf_entry<meter_watch_entry<mw::R2>>},
        {mw::B3, leaf_entry<meter_watch_entry<mw::B3>>}, {mw::NO, leaf_entry<meter_watch_entry<mw::NO>>},
        {bf::START, leaf_entry<blink_font_entry<bf::START>>}, {bf::W0, leaf_entry<blink_font_entry<bf::W0>>},
        {bf::TOP, leaf_entry<blink_font_entry<bf::TOP>>}, {bf::R_PAL1, leaf_entry<blink_font_entry<bf::R_PAL1>>},
        {bf::LP3, leaf_entry<blink_font_entry<bf::LP3>>}, {bf::LP3B, leaf_entry<blink_font_entry<bf::LP3B>>},
        {bf::LP3C, leaf_entry<blink_font_entry<bf::LP3C>>}, {bf::X2, leaf_entry<blink_font_entry<bf::X2>>},
        {bf::W2, leaf_entry<blink_font_entry<bf::W2>>}, {bf::R_PAL2, leaf_entry<blink_font_entry<bf::R_PAL2>>},
        {bf::LP4, leaf_entry<blink_font_entry<bf::LP4>>}, {bf::LP4B, leaf_entry<blink_font_entry<bf::LP4B>>},
        {bf::LP4C, leaf_entry<blink_font_entry<bf::LP4C>>}, {bf::X3, leaf_entry<blink_font_entry<bf::X3>>},
        {bf::W3, leaf_entry<blink_font_entry<bf::W3>>}, {bf::DIE, leaf_entry<blink_font_entry<bf::DIE>>},
        {FLASH_COMBO, leaf_entry<combo_flash_entry<FLASH_COMBO>>}, {FC_R_PAL, leaf_entry<combo_flash_entry<FC_R_PAL>>},
        {FC_AGAIN, leaf_entry<combo_flash_entry<FC_AGAIN>>}, {FC_R_SETUP, leaf_entry<combo_flash_entry<FC_R_SETUP>>},
        {FC_R_ANIM, leaf_entry<combo_flash_entry<FC_R_ANIM>>}, {FC_WAKE, leaf_entry<combo_flash_entry<FC_WAKE>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "LIFEBAR movers (a loop or its wake)")) {
            error = "cannot register native LIFEBAR movers";
            return false;
        }
    return true;
}

}  // namespace wwf::native
