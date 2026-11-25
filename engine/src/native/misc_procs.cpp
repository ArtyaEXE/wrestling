// Small processes that kept whole frames on the original (exit from the core, stage 2):
//  - WRESTLE.ASM DO_SET_IMAGES: set_images each tick (SLOOP 1) - wrestlers drawn while the rest waits (win screens,
//    the ending, the attract mode's demo stills);
//  - ATTRACT.ASM MOVE_BACK_OFF_SCREEN: the world 2 pixels left and down each tick, BGND_UD1 (SLOOP 1);
//  - SPECIAL.ASM __blk1141 #lp: the ending's secret button code - each tick the switches; a fresh press (all
//    released since the last one: a11) equal to the next entry of butn_lst moves on, a wrong one starts over; the
//    whole list: octopus2 = 1, SUCIDE;
//  - WRESTLE.ASM switch_unstack: the queued switch events become processes;
//  - SPECIAL.ASM ROTATE_TEXT: the ending's turning text;
//  - AUDIT.ASM COIN_LOOP (a coin's drop timing), WRESTLE.ASM plyr_strtb1/2 (start buttons) up to the real work.
// The callees (set_images, BGND_UD1, PRCSLP) are native at the dispatcher; their returns are entries here.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCSLP = 0xFF818480u, PRCLSP = 0xFF818490u, SUCIDE = 0xFF8185E0u, SET_IMAGES = 0xFF856420u,
                   BGND_UD1 = 0xFF819F80u;

// SLOOP 1 back to `loop`.
bool sloop1(gsp_t *c, Blocks &blk, uint32_t at, uint32_t loop)
{
    LEAF_BLK(at, 3);
    c->r[A0] = 1;                                                   // movk
    c->r[A7] = mov(c, loop);
    c->pc = PRCLSP;
    return false;
}

constexpr uint32_t DSI = 0xFF8261B0u, DSI_R = 0xFF8261E0u;
Probe p_dsi("DO_SET_IMAGES: a tick");
bool do_set_images(gsp_t *c, Blocks &blk)
{
    hit(p_dsi);
    LEAF_BLK(DSI, 1);
    call_original(c, SET_IMAGES, DSI_R);
    return false;
}
bool do_set_images_r(gsp_t *c, Blocks &blk) { return sloop1(c, blk, DSI_R, DSI); }

constexpr uint32_t MBO = 0xFF8D2560u, MBO_R = 0xFF8D26B0u, WORLDTLX = 0x01000130u, WORLDTLY = 0x01000150u;
Probe p_mbo("MOVE_BACK_OFF_SCREEN: a tick");
bool move_back_off(gsp_t *c, Blocks &blk)
{
    hit(p_mbo);
    LEAF_BLK(MBO, 7);
    c->r[A0] = mov_ld(c, WORLDTLX, 1);
    c->r[A0] = gsp_sub(c, c->r[A0], 0x00020000u, 0);
    gsp_st(c, WORLDTLX, 1, c->r[A0]);
    c->r[A0] = mov_ld(c, WORLDTLY, 1);
    c->r[A0] = gsp_add(c, c->r[A0], 0x00020000u, 0);
    gsp_st(c, WORLDTLY, 1, c->r[A0]);
    call_original(c, BGND_UD1, MBO_R);
    return false;
}
bool move_back_off_r(gsp_t *c, Blocks &blk) { return sloop1(c, blk, MBO_R, MBO); }

namespace bc {
constexpr uint32_t LP = 0xFF8730C0u, WAKE = 0xFF873100u, BUTN_LST = 0xFF873300u, SWITCH_ADDR = 0x010F2150u,
                   OCTOPUS2 = 0x01163280u;
}
Probe p_bc("ending: secret button code: a tick"), p_bc_step("ending: secret button code: the next button"),
    p_bc_done("ending: secret button code: entered");
bool button_code_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace bc;
    if (at == WAKE) goto wake;
    for (;;) {
        LEAF_BLK(LP, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP, WAKE);
        return false;
    wake:
        hit(p_bc);
        LEAF_BLK(WAKE, 5);
        c->r[A0] = mov_ld(c, SWITCH_ADDR, 1);                       // _switch_addr
        c->r[A0] = in_word(c, kInSwitch, c->r[A0]);
        c->r[A0] = gsp_zext(c->r[A0], c->fs[0]);
        c->z = c->r[A0] == 0;
        gsp_sub(c, c->r[A0], 0xFFFF, 0);
        if (c->z) {                                                 // nothing held (active low)
            LEAF_BLK(0xFF873190u, 2);
            c->r[A11] = 0;
            c->z = 1;
            continue;
        }
        LEAF_BLK(0xFF8731B0u, 2);                                   // #tag1
        c->r[A11] = mov(c, c->r[A11]);
        if (!c->z) continue;                                        // still held since the last one
        LEAF_BLK(0xFF8731D0u, 5);
        c->r[A11] = gsp_add(c, c->r[A11], 1, 0);
        c->r[A1] = mov_ld(c, c->r[A9], 0);
        c->r[A1] = gsp_zext(c->r[A1], c->fs[0]);
        c->z = c->r[A1] == 0;
        gsp_sub(c, c->r[A1], c->r[A0], 0);
        if (!c->z) {
            LEAF_BLK(0xFF873220u, 2);                               // wrong: from the start
            c->r[A9] = mov(c, BUTN_LST);
            continue;
        }
        hit(p_bc_step);
        LEAF_BLK(0xFF873260u, 3);                                   // #yes
        c->r[A9] = gsp_add(c, c->r[A9], 0x10, 0);
        c->r[A0] = mov_ld(c, c->r[A9], 0);
        if (!c->z) continue;
        break;
    }
    hit(p_bc_done);
    LEAF_BLK(0xFF873290u, 3);
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, OCTOPUS2, 0, c->r[A0]);
    c->pc = SUCIDE;
    return false;
}
template <uint32_t A>
bool button_code_entry(gsp_t *c, Blocks &blk) { return button_code_at(c, blk, A); }

// WRESTLE.ASM switch_unstack (__blk266 #lp): the switch events queued since the last tick (swstack_p up to
// swstacktop), while there is a free process: each event's switch number (low 5 bits) picks a switch_t entry
// (3 words: id, routine) - none: skipped; one: a process (GETPRC, a13 = ACTIVE). RETS.
namespace swu {
constexpr uint32_t TOP = 0xFF81D2F0u, MORE = 0xFF81D360u, R_GP = 0xFF81D4F0u, SWSTACK_P = 0x010F22C0u, SWSTACKTOP = 0x010F26E0u,
                   FREE = 0x01000020u, SWITCH_T = 0xFF81D510u, ACTIVE = 0x01000000u;
}
Probe p_swu("switch_unstack: an event"), p_swu_proc("switch_unstack: a process");
// MORE: mainlp's native copy found the stack not empty and hands over here.
bool switch_unstack_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace swu;
    if (at == R_GP) goto r_gp;
    if (at == MORE) goto more;
    for (;;) {
        LEAF_BLK(TOP, 3);
        c->r[A3] = mov_ld(c, SWSTACK_P, 1);
        gsp_sub(c, c->r[A3], SWSTACKTOP, 0);
        if (c->z) break;
    more:
        LEAF_BLK(MORE, 2);
        c->r[A0] = mov_ld(c, FREE, 1);
        if (c->z) break;
        hit(p_swu);
        LEAF_BLK(0xFF81D3A0u, 10);
        c->r[A0] = mov_ld(c, c->r[A3], 0);
        c->r[A3] += c->fs[0];
        gsp_st(c, SWSTACK_P, 1, c->r[A3]);
        c->r[A0] = gsp_sll(c, c->r[A0], 27);
        c->r[A0] = gsp_srl(c, c->r[A0], 23);
        c->r[A2] = mov(c, c->r[A0]);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A0], 0);
        c->r[A2] = gsp_add(c, c->r[A2], SWITCH_T, 0);
        c->r[A1] = mov_ld(c, c->r[A2], 0);
        c->r[A2] += c->fs[0];
        if (c->z) continue;
        hit(p_swu_proc);
        LEAF_BLK(0xFF81D480u, 3);
        c->r[A7] = mov_ld(c, c->r[A2], 1);
        c->r[A2] += c->fs[1];
        c->r[A13] = mov(c, ACTIVE);
        if (!call_leaf(c, R_GP, getprc)) return false;
    r_gp:
        LEAF_BLK(R_GP, 1);                                          // jruc #lp
    }
    LEAF_BLK(0xFF81D500u, 1);                                       // #x
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool switch_unstack_entry(gsp_t *c, Blocks &blk) { return switch_unstack_at(c, blk, A); }

// SPECIAL.ASM ROTATE_TEXT (a process; a9 = the angle step count, a10 = the text objects' id, a13's list from
// FIND_ALL_TEXT): every 2 ticks the line's height and scale from SIN_TABLE (WORK_OUT_LINE_Y_AND_SCALE), put on
// each text object (PUT_IN_SCALE_AND_YPOS: y, scale, x around 200 by the scale), a9 down; past 0 the text goes
// (obj_del1c), SUCIDE.
namespace rt {
constexpr uint32_t TOP = 0xFF871E80u, R_SLP = 0xFF871ED0u, R_WORK = 0xFF871EF0u, R_PUT = 0xFF871F10u,
                   R_DEL = 0xFF871F70u, PUT = 0xFF872100u, WORK = 0xFF872290u, SIN_TABLE = 0xFF872540u,
                   OBJ_DEL1C = 0xFF803AF0u, Y_CENTER = 0x70, LIST_START = 0x120;
}
Probe p_rt("ROTATE_TEXT: a step"), p_rt_low("ROTATE_TEXT: lower half"), p_rt_cap("ROTATE_TEXT: scale capped");
// WORK_OUT_LINE_Y_AND_SCALE: a9 -> a1 = y, a3 / a4 = the scales (a0, a5, a7, a14 used).
bool rt_work(gsp_t *c, Blocks &blk)
{
    using namespace rt;
    LEAF_BLK(WORK, 13);
    c->r[A14] = mov(c, c->r[A9]);
    c->r[A14] = gsp_sll(c, c->r[A14], 4);
    c->r[A14] = gsp_add(c, c->r[A14], SIN_TABLE, 0);
    c->r[A1] = mov_ld(c, c->r[A14], 0);
    c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);                         // neg
    c->r[A1] = gsp_sll(c, c->r[A1], 24);
    c->r[A1] = gsp_srl(c, c->r[A1], 24);
    c->r[A5] = mov(c, c->r[A1]);
    c->r[A3] = mov(c, Y_CENTER);
    gsp_mpys(c, A3, A1);
    c->r[A1] = gsp_srl(c, c->r[A1], 8);
    gsp_sub(c, c->r[A9], 90, 0);
    if (!is_lt(c)) {
        hit(p_rt_low);
        LEAF_BLK(0xFF8723A0u, 4);
        c->r[A0] = mov(c, Y_CENTER);
        c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A1] = gsp_add(c, c->r[A1], Y_CENTER, 0);
    }
    LEAF_BLK(0xFF872400u, 5);                                       // Y_POSITION_CORRECT
    c->r[A1] = gsp_add(c, c->r[A1], 10, 0);
    c->r[A3] = mov(c, 0x10000);
    gsp_divu(c, A5, A3);
    gsp_sub(c, c->r[A3], 0xB00, 0);
    if (!is_lt(c)) {
        hit(p_rt_cap);
        LEAF_BLK(0xFF872490u, 1);
        c->r[A3] = mov(c, 0xB00);
    }
    LEAF_BLK(0xFF8724B0u, 7);                                       // NO_SCALE_PROBLEM
    c->r[A5] = mov(c, c->r[A3]);
    c->r[A5] = gsp_sub(c, c->r[A5], 0x100, 0);
    c->r[A7] = 0x18;                                                // movk
    gsp_divu(c, A7, A5);
    c->r[A5] = gsp_add(c, c->r[A5], 0x100, 0);
    c->r[A4] = mov(c, c->r[A5]);
    leaf_rets(c);
    return true;
}
// PUT_IN_SCALE_AND_YPOS: every object of a13's list (0-ended): y = a1, scales a3 / a4, x = 200 + OMISC scaled.
bool rt_put(gsp_t *c, Blocks &blk)
{
    using namespace rt;
    LEAF_BLK(PUT, 2);
    c->r[A2] = mov(c, c->r[A13]);
    c->r[A2] = gsp_add(c, c->r[A2], LIST_START, 0);
    for (;;) {
        LEAF_BLK(0xFF872130u, 2);                                   // POS_NEXT_OBJ
        c->r[A8] = mov_ld(c, c->r[A2], 1);
        c->r[A2] += c->fs[1];
        if (c->z) break;
        LEAF_BLK(0xFF872150u, 11);
        gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A1]);                    // OYPOS
        gsp_st(c, c->r[A8] + 0x250, 0, c->r[A3]);                   // OSCALE+10h
        gsp_st(c, c->r[A8] + 0x240, 0, c->r[A4]);                   // OSCALE
        c->r[A7] = mov_ld(c, c->r[A8] + 0x210, 0);                  // OMISC
        c->r[A5] = mov(c, 0x10000);
        gsp_divu(c, A4, A5);
        gsp_mpyu(c, A5, A7);
        c->r[A7] = gsp_srl(c, c->r[A7], 8);
        c->r[A7] = gsp_add(c, c->r[A7], 200, 0);
        gsp_st(c, c->r[A8] + 0x90, 0, c->r[A7]);                    // OXPOS
    }
    LEAF_BLK(0xFF872280u, 1);                                       // REACHED_END_OF_LIST
    leaf_rets(c);
    return true;
}
bool rotate_text_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace rt;
    switch (at) {
    case TOP: break;
    case R_SLP: goto r_slp;
    case R_WORK: goto r_work;
    case R_PUT: goto r_put;
    case R_DEL: goto r_del;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(TOP, 2);
        c->r[A0] = mov(c, 2);
        call_original(c, PRCSLP, R_SLP);
        return false;
    r_slp:
        hit(p_rt);
        LEAF_BLK(R_SLP, 1);
        if (!call_leaf(c, R_WORK, rt_work)) return false;
    r_work:
        LEAF_BLK(R_WORK, 1);
        if (!call_leaf(c, R_PUT, rt_put)) return false;
    r_put:
        LEAF_BLK(R_PUT, 2);
        c->r[A9] = gsp_sub(c, c->r[A9], 1, 0);
        if (c->n) break;                                            // jrnn ROTATE_TEXT
    }
    LEAF_BLK(0xFF871F30u, 2);
    c->r[A0] = mov(c, c->r[A10]);
    call_original(c, OBJ_DEL1C, R_DEL);
    return false;
r_del:
    LEAF_BLK(R_DEL, 1);
    c->pc = SUCIDE;
    return false;
}
template <uint32_t A>
bool rotate_text_entry(gsp_t *c, Blocks &blk) { return rotate_text_at(c, blk, A); }

// AUDIT.ASM COIN_LOOP (VALID_COIN's drop timing; a10 = the coin's timer byte): SLEEPK 1 while the timer is above 0
// (DIRQ counts it down); then the credit (SLAM_P, getcoin, audits, counters, credits): the original.
namespace cl {
constexpr uint32_t LOOP = 0xFF904B70u, WAKE = 0xFF904BB0u, DONE = 0xFF904BD0u;
}
Probe p_coin("COIN_LOOP: a tick");
bool coin_loop_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace cl;
    if (at == WAKE) goto wake;
    for (;;) {
        LEAF_BLK(LOOP, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP, WAKE);
        return false;
    wake:
        hit(p_coin);
        LEAF_BLK(WAKE, 2);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A10], 8), 8));    // movb *a10,a0
        if (!is_gt(c)) break;
    }
    continue_original(c, DONE);
    return false;
}
template <uint32_t A>
bool coin_loop_entry(gsp_t *c, Blocks &blk) { return coin_loop_at(c, blk, A); }

// WRESTLE.ASM plyr_strtb1 / plyr_strtb2 (the start button's process; a8 = the player): not while the game shows
// diagnostics (GAMSTATE < 0) or the ending (INPARTY), nor for a player already in (PSTATUS): SUCIDE. A player
// joining: the original.
namespace ps {
constexpr uint32_t B1 = 0xFF81DB90u, B2 = 0xFF81DBB0u, GO = 0xFF81DBC0u, JOIN = 0xFF81DCB0u, GAMSTATE = 0x010F27E0u,
                   PSTATUS = 0x010F2260u, INPARTY = 6;
}
Probe p_ps_in("plyr_strtb: the player is in already"), p_ps_join("plyr_strtb: a player joins (the original)");
bool plyr_start_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace ps;
    if (at == B1) {
        LEAF_BLK(B1, 2);
        c->r[A8] = 0;                                               // clr
        c->z = 1;
    } else {
        LEAF_BLK(B2, 1);
        c->r[A8] = 1;                                               // movk
    }
    LEAF_BLK(GO, 2);                                                // #go
    c->r[A0] = mov_ld(c, GAMSTATE, 0);
    if (!c->n) {
        LEAF_BLK(0xFF81DC10u, 2);
        gsp_sub(c, c->r[A0], INPARTY, 0);
        if (!c->z) {
            LEAF_BLK(0xFF81DC50u, 3);
            c->r[A14] = mov_ld(c, PSTATUS, 0);
            c->z = !((c->r[A14] >> (c->r[A8] & 31)) & 1);           // btst a8,a14
            if (c->z) {
                hit(p_ps_join);
                continue_original(c, JOIN);
                return false;
            }
            hit(p_ps_in);
        }
    }
    LEAF_BLK(0xFF81EFA0u, 1);                                       // #die
    c->pc = SUCIDE;
    return false;
}
template <uint32_t A>
bool plyr_start_entry(gsp_t *c, Blocks &blk) { return plyr_start_at(c, blk, A); }

// AUDIT.ASM, the credits screen process (crd_updatetxt's page, __blk8): after the text, #lp - 4 seconds of ticks
// (SLEEPK 1), each the buttons of both players (get_all_buttons_cur2); a button: bounce_snd (triple_sound), then the
// page goes (KILL_CRD2 when a10 says so, else KILL_CRD); none: a10 checked, #lp1 - 10 more seconds the same way, the
// page goes either way (KILL_CRD). The callees are native at the dispatcher; their returns are entries here.
namespace cw {
constexpr uint32_t TOP = 0xFF906D50u, LP = 0xFF906D70u, WAKE = 0xFF906DB0u, R_GAB = 0xFF906DE0u, SND = 0xFF906DF0u,
                   R_SND = 0xFF906E40u, KILL = 0xFF906E60u, NOB = 0xFF906E70u, CK2 = 0xFF906E80u, TOP1 = 0xFF906EA0u,
                   LP1 = 0xFF906EC0u, WAKE1 = 0xFF906F00u, R_GAB1 = 0xFF906F30u, SND1 = 0xFF906F40u,
                   R_SND1 = 0xFF906F90u, NOB1 = 0xFF906FA0u, KILL_CRD = 0xFF906FB0u, KILL_CRD2 = 0xFF907100u,
                   GABC2 = 0xFF814420u, TRIPLE_SOUND = 0xFF8ACE40u, BOUNCE_SND = 1;
constexpr uint32_t ALL[] = {TOP, LP, WAKE, R_GAB, SND, R_SND, KILL, NOB, CK2, TOP1, LP1, WAKE1, R_GAB1, SND1,
                            R_SND1, NOB1};
}
Probe p_cw("credits screen: a tick"), p_cw_btn("credits screen: a button"), p_cw_more("credits screen: 10 s more");
bool credits_wait_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace cw;
    switch (at) {
    case TOP: goto top;
    case LP: goto lp;
    case WAKE: goto wake;
    case R_GAB: goto r_gab;
    case SND: goto snd;
    case R_SND: goto r_snd;
    case KILL: goto kill;
    case NOB: goto nob;
    case CK2: goto ck2;
    case TOP1: goto top1;
    case LP1: goto lp1;
    case WAKE1: goto wake1;
    case R_GAB1: goto r_gab1;
    case SND1: goto snd1;
    case R_SND1: goto r_snd1;
    case NOB1: goto nob1;
    default: return false;
    }
top:
    LEAF_BLK(TOP, 1);
    c->r[A11] = mov(c, 0xD4);                                       // movi 4*TSEC,a11
lp:
    LEAF_BLK(LP, 2);                                                // #lp
    c->r[A0] = 1;                                                   // movk 1,a0
    call_original(c, PRCSLP, WAKE);
    return false;
wake:
    hit(p_cw);
    LEAF_BLK(WAKE, 1);
    call_original(c, GABC2, R_GAB);
    return false;
r_gab:
    LEAF_BLK(R_GAB, 1);
    if (c->z) goto nob;                                             // jrz #nob
snd:
    hit(p_cw_btn);
    LEAF_BLK(SND, 2);
    c->r[A0] = mov(c, BOUNCE_SND);                                  // movi bounce_snd,a0
    call_original(c, TRIPLE_SOUND, R_SND);
    return false;
r_snd:
    LEAF_BLK(R_SND, 2);
    c->r[A10] = mov(c, c->r[A10]);
    if (!c->z) {                                                    // jrnz KILL_CRD2
        continue_original(c, KILL_CRD2);
        return false;
    }
kill:
    LEAF_BLK(KILL, 1);                                              // jruc KILL_CRD
    continue_original(c, KILL_CRD);
    return false;
nob:
    LEAF_BLK(NOB, 1);                                               // #nob
    if (--c->r[A11] != 0) goto lp;                                  // dsj a11,#lp
ck2:
    LEAF_BLK(CK2, 2);                                               // #ck2
    c->r[A10] = mov(c, c->r[A10]);
    if (!c->z) {
        continue_original(c, KILL_CRD2);
        return false;
    }
top1:
    hit(p_cw_more);
    LEAF_BLK(TOP1, 1);
    c->r[A11] = mov(c, 0x212);                                      // movi 10*TSEC,a11
lp1:
    LEAF_BLK(LP1, 2);                                               // #lp1
    c->r[A0] = 1;
    call_original(c, PRCSLP, WAKE1);
    return false;
wake1:
    hit(p_cw);
    LEAF_BLK(WAKE1, 1);
    call_original(c, GABC2, R_GAB1);
    return false;
r_gab1:
    LEAF_BLK(R_GAB1, 1);
    if (c->z) goto nob1;                                            // jrz #nob1
snd1:
    hit(p_cw_btn);
    LEAF_BLK(SND1, 2);
    c->r[A0] = mov(c, BOUNCE_SND);
    call_original(c, TRIPLE_SOUND, R_SND1);
    return false;
r_snd1:
    LEAF_BLK(R_SND1, 1);                                            // jruc KILL_CRD
    continue_original(c, KILL_CRD);
    return false;
nob1:
    LEAF_BLK(NOB1, 1);                                              // #nob1
    if (--c->r[A11] != 0) goto lp1;                                 // dsj a11,#lp1
    continue_original(c, KILL_CRD);                                 // falls into KILL_CRD
    return false;
}
template <uint32_t A>
bool credits_wait_entry(gsp_t *c, Blocks &blk) { return credits_wait_at(c, blk, A); }

// DCSSOUND.ASM SET_LOWER_VOL (a1 = channel, a0 = volume 0-255): the board's channel volume command 55AB + a1, then
// the volume word vv and its complement (vv << 8 | ~vv & 0FFh), both by SNDSND. Its RETS is native already.
// FADE_MASTER_VOL (a process; a11 = channel, a8 = ticks): from the operator's volume (ADJVOLUME, 28 if out of 0-255)
// down to 0 in a8 equal steps (16.16), one SET_LOWER_VOL a tick (SLEEPK 1), then 0 and SUCIDE. The callees (GET_ADJ,
// SNDSND, PRCSLP) are native at the dispatcher; their returns are entries here.
namespace fv {
constexpr uint32_t TOP = 0xFF8B8600u, R_ADJ = 0xFF8B8650u, HI = 0xFF8B8680u, GOOD = 0xFF8B86B0u, BAD = 0xFF8B86C0u,
                   OK = 0xFF8B86E0u, NEXT = 0xFF8B8720u, R_SLV1 = 0xFF8B8780u, R_SLP = 0xFF8B87C0u,
                   LAST = 0xFF8B87D0u, R_SLV2 = 0xFF8B8810u, SLV = 0xFF8B8840u, SLV_R1 = 0xFF8B88A0u,
                   SLV_RETS = 0xFF8B8930u, GET_ADJ = 0xFF90AE80u, SNDSND = 0xFF8AE680u, ADJVOLUME = 0x1C;
}
Probe p_slv("SET_LOWER_VOL: a channel volume sent"), p_fv("FADE_MASTER_VOL: a step"),
    p_fv_bad("FADE_MASTER_VOL: the operator's volume out of range (28)");
bool set_lower_vol_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fv;
    if (at == SLV_R1) goto r1;
    if (at != SLV) return false;
    hit(p_slv);
    LEAF_BLK(SLV, 3);
    c->r[A3] = mov(c, 0x55AB);                                      // movi 55ABH,a3
    c->r[A3] = gsp_add(c, c->r[A3], c->r[A1], 0);
    call_original(c, SNDSND, SLV_R1);
    return false;
r1:
    LEAF_BLK(SLV_R1, 7);
    c->r[A3] = mov(c, c->r[A0]);
    c->r[A0] = gsp_sll(c, c->r[A0], 8);
    c->r[A3] = ~c->r[A3];                                           // not
    c->z = c->r[A3] == 0;
    c->r[A3] = gsp_sll(c, c->r[A3], 24);
    c->r[A3] = gsp_srl(c, c->r[A3], 24);
    c->r[A3] |= c->r[A0];                                           // or
    c->z = c->r[A3] == 0;
    call_original(c, SNDSND, SLV_RETS);
    return false;
}
template <uint32_t A>
bool set_lower_vol_entry(gsp_t *c, Blocks &blk) { return set_lower_vol_at(c, blk, A); }

bool fade_vol_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fv;
    switch (at) {
    case TOP: break;
    case R_ADJ: goto r_adj;
    case HI: goto hi;
    case GOOD: goto good;
    case BAD: goto bad;
    case OK: goto ok;
    case NEXT: goto next;
    case R_SLV1: goto r_slv1;
    case R_SLP: goto r_slp;
    case LAST: goto last;
    case R_SLV2: goto r_slv2;
    default: return false;
    }
    LEAF_BLK(TOP, 2);
    c->r[A0] = mov(c, ADJVOLUME);
    call_original(c, GET_ADJ, R_ADJ);
    return false;
r_adj:
    LEAF_BLK(R_ADJ, 2);                                             // BADCHK a0,0,255,28
    gsp_sub(c, c->r[A0], 0, 0);
    if (is_lt(c)) goto bad;
hi:
    LEAF_BLK(HI, 2);
    gsp_sub(c, c->r[A0], 255, 0);
    if (is_gt(c)) goto bad;
good:
    LEAF_BLK(GOOD, 1);
    goto ok;
bad:
    hit(p_fv_bad);
    LEAF_BLK(BAD, 1);
    c->r[A0] = mov(c, 28);
ok:
    LEAF_BLK(OK, 4);
    c->r[A9] = mov(c, c->r[A0]);
    c->r[A9] = gsp_sll(c, c->r[A9], 16);
    c->r[A10] = mov(c, c->r[A9]);
    gsp_divu(c, A8, A9);                                            // divu a8,a9: the step
    for (;;) {
    next:
        hit(p_fv);
        LEAF_BLK(NEXT, 5);                                          // NEXT_FADE
        c->r[A10] = gsp_sub(c, c->r[A10], c->r[A9], 0);
        c->r[A0] = mov(c, c->r[A10]);
        c->r[A0] = gsp_srl(c, c->r[A0], 16);
        c->r[A1] = mov(c, c->r[A11]);
        call_original(c, SLV, R_SLV1);                              // callr SET_LOWER_VOL
        return false;
    r_slv1:
        LEAF_BLK(R_SLV1, 2);
        c->r[A0] = 1;                                               // movk 1,a0: SLEEPK 1
        call_original(c, PRCSLP, R_SLP);
        return false;
    r_slp:
        LEAF_BLK(R_SLP, 1);
        if (--c->r[A8] == 0) break;                                 // dsjs a8,NEXT_FADE
    }
last:
    LEAF_BLK(LAST, 3);
    c->r[A0] = 0;                                                   // clr
    c->z = 1;
    c->r[A1] = mov(c, c->r[A11]);
    call_original(c, SLV, R_SLV2);
    return false;
r_slv2:
    LEAF_BLK(R_SLV2, 1);
    c->pc = SUCIDE;                                                 // jauc SUCIDE
    return false;
}
template <uint32_t A>
bool fade_vol_entry(gsp_t *c, Blocks &blk) { return fade_vol_at(c, blk, A); }

// ATTRACT.ASM, the DCS logo coming apart into its pixels (DCS_LOGO sets WHICH_SCREEN, DISPLAY calls it each frame):
// SET_UP_PAL loads the DMA registers (its palette DCS_PAL for the CPU's own writes to the bitmap, a 4 x 4 blit);
// ADD_PIXEL_VEL: 966 pixel groups of DCS_BIT_TABLE fall (y velocity += 1F0h), bouncing off y FA000h, each written
// as three longs (4 pixels, 3 rows) into the page being drawn; ADD_PIXEL_ROT: 44 rows of 31 groups fly apart along x,
// two longs each. Every block is an entry (the frame's time can run out in any; VEL runs with interrupts off).
namespace dcs {
constexpr uint32_t VEL = 0xFF8DAED0u, VEL_R = 0xFF8DAF50u, VEL_NEXT = 0xFF8DB120u, VEL_Y = 0xFF8DB160u,
                   VEL_PLOT = 0xFF8DB190u, VEL_DSJ = 0xFF8DB260u, VEL_END = 0xFF8DB270u, VEL_BOUNCE = 0xFF8DB290u,
                   VEL_END2 = 0xFF8DB300u, PAL = 0xFF8DB320u, PAL_SET = 0xFF8DB340u, ROT = 0xFF8DB4B0u,
                   ROT_R = 0xFF8DB530u, ROT_NEXT = 0xFF8DB720u, ROT_ROW = 0xFF8DB800u, ROT_END = 0xFF8DB840u,
                   DMACTRL = 0x01A00010u, DMAREGS = 0x01A000C0u, DCS_PAL = 0x011174C0u, DCS_BIT_TABLE = 0x011174D0u,
                   PAGE_ADDR = 0x010000D0u;
constexpr int B1 = 17, B2 = 18;
}
Probe p_dcs_pal("DCS logo: SET_UP_PAL"), p_dcs_vel("DCS logo: a falling pixel group"),
    p_dcs_bounce("DCS logo: a group bounces"), p_dcs_still("DCS logo: a group at rest (no plot)"),
    p_dcs_rot("DCS logo: a flying pixel group");
// SET_UP_PAL (a3 = palette; b1 = DMACTRL): the DMA's idle wait (never busy here), then the registers from the top
// down: scales 100h, palette a3, size 4 x 4, position 0, image address 20000000h, control E002h (its write starts it).
bool set_up_pal_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace dcs;
    if (at == PAL_SET) goto set;
    if (at != PAL) return false;
    for (;;) {
        hit(p_dcs_pal);
        LEAF_BLK(PAL, 2);
        c->r[B2] = mov_ld(c, c->r[B1], 1);                          // move *b1,b2,L
        if (!c->n) break;                                           // jrn SET_UP_PAL
    }
set:
    LEAF_BLK(PAL_SET, 10);
    for (int r : {A2, A3, A4, A5, A6, A7, A9}) {                    // mmtm sp,a2,a3,a4,a5,a6,a7,a9
        c->r[GSP_SP] -= 32;
        gsp_wr(c, c->r[GSP_SP], 32, c->r[r]);
    }
    c->r[A2] = mov(c, 0x01000100u);
    c->r[A4] = mov(c, 0x00040004u);
    c->r[A5] = 0;                                                   // clr
    c->z = 1;
    c->r[A6] = mov(c, 0x20000000u);
    c->r[A9] = mov(c, 0xE0020000u);
    c->r[A7] = mov(c, DMAREGS);
    for (int r : {A2, A3, A4, A5, A6, A9}) {                        // mmtm a7,a2,a3,a4,a5,a6,a9: the DMA registers
        c->r[A7] -= 32;
        gsp_wr(c, c->r[A7], 32, c->r[r]);
    }
    for (int r : {A9, A7, A6, A5, A4, A3, A2}) {                    // mmfm sp,a2,a3,a4,a5,a6,a7,a9
        c->r[r] = gsp_rd(c, c->r[GSP_SP], 32);
        c->r[GSP_SP] += 32;
    }
    leaf_rets(c);
    return true;
}
bool set_up_pal(gsp_t *c, Blocks &blk) { return set_up_pal_at(c, blk, dcs::PAL); }
template <uint32_t A>
bool set_up_pal_entry(gsp_t *c, Blocks &blk) { return set_up_pal_at(c, blk, A); }

bool add_pixel_vel_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace dcs;
    switch (at) {
    case VEL: break;
    case VEL_R: goto r;
    case VEL_NEXT: goto next;
    case VEL_Y: goto y;
    case VEL_PLOT: goto plot;
    case VEL_DSJ: goto dsj;
    case VEL_END: goto end;
    case VEL_BOUNCE: goto bounce;
    case VEL_END2: goto end2;
    default: return false;
    }
    LEAF_BLK(VEL, 3);
    c->r[B1] = mov(c, DMACTRL);
    c->r[A3] = mov_ld(c, DCS_PAL, 0);
    if (!call_leaf(c, VEL_R, set_up_pal)) return false;
r:
    LEAF_BLK(VEL_R, 14);
    c->r[A4] = mov(c, 0x1F0);
    c->r[A9] = mov(c, 966);
    c->r[A12] = mov(c, 3 * 32);
    c->r[A14] = mov_ld(c, PAGE_ADDR + 0x10, 0);
    c->r[A10] = mov_ld(c, PAGE_ADDR, 0);
    c->r[A10] = gsp_sll(c, c->r[A10], 3);
    c->r[A14] = gsp_sll(c, c->r[A14], 12);
    c->r[A10] |= c->r[A14];                                         // or
    c->z = c->r[A10] == 0;
    c->r[A14] = mov(c, 0xFA000u);
    c->r[A13] = mov(c, 0xFF000u);
    c->r[A11] = mov(c, 0xFFFF8u);
    gsp_push(c, gsp_get_st(c));                                     // pushst
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A8] = mov(c, DCS_BIT_TABLE);
    for (;;) {
    next:
        LEAF_BLK(VEL_NEXT, 3);                                      // NEXT_PIXEL_VEL
        for (int rr : {A7, A6, A5, A3, A2, A1, A0}) {               // mmfm a8,a0,a1,a2,a3,a5,a6,a7
            c->r[rr] = gsp_rd(c, c->r[A8], 32);
            c->r[A8] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A4], 0);              // y acceleration
        if (c->z) {
            hit(p_dcs_still);
            goto dsj;                                               // jrz NO_PLOT_ANYTHING
        }
    y:
        LEAF_BLK(VEL_Y, 3);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A2], 0);
        gsp_sub(c, c->r[A0], c->r[A14], 0);
        if (!is_lt(c)) goto bounce;                                 // jrge NO_WORRY_ABOUT_Y_BOUNCE
    plot:
        hit(p_dcs_vel);
        LEAF_BLK(VEL_PLOT, 10);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A3], 0);
        for (int rr : {A0, A1, A2}) {                               // mmtm a8,a0,a1,a2
            c->r[A8] -= 32;
            gsp_wr(c, c->r[A8], 32, c->r[rr]);
        }
        c->r[A1] &= c->r[A11];
        c->z = c->r[A1] == 0;
        c->r[A0] &= c->r[A13];
        c->z = c->r[A0] == 0;
        c->r[A1] |= c->r[A0];
        c->z = c->r[A1] == 0;
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A10], 0);
        gsp_st(c, c->r[A1], 1, c->r[A7]);                           // 4 pixels, 3 rows
        gsp_st(c, c->r[A1] + 0x1000, 1, c->r[A6]);
        gsp_st(c, c->r[A1] + 0x2000, 1, c->r[A5]);
        c->r[A8] = gsp_add(c, c->r[A8], c->r[A12], 0);
    dsj:
        LEAF_BLK(VEL_DSJ, 1);                                       // NO_PLOT_ANYTHING
        if (--c->r[A9] != 0) continue;                              // dsjs a9,NEXT_PIXEL_VEL
    end:
        LEAF_BLK(VEL_END, 2);
        gsp_set_st(c, gsp_pop(c));                                  // popst
        leaf_rets(c);
        return true;
    bounce:
        hit(p_dcs_bounce);
        LEAF_BLK(VEL_BOUNCE, 6);                                    // NO_WORRY_ABOUT_Y_BOUNCE
        c->r[A2] = mov(c, c->r[A4]);
        c->r[A2] = gsp_sub(c, 0, c->r[A2], 0);                      // neg
        for (int rr : {A0, A1, A2}) {
            c->r[A8] -= 32;
            gsp_wr(c, c->r[A8], 32, c->r[rr]);
        }
        c->r[A8] = gsp_add(c, c->r[A8], c->r[A12], 0);
        c->r[A9] = gsp_sub(c, c->r[A9], 1, 0);                      // dec
        if (!c->z) continue;                                        // jrnz NEXT_PIXEL_VEL
        break;
    }
end2:
    LEAF_BLK(VEL_END2, 2);
    gsp_set_st(c, gsp_pop(c));
    leaf_rets(c);
    return true;
}
bool add_pixel_vel(gsp_t *c, Blocks &blk) { return add_pixel_vel_at(c, blk, dcs::VEL); }
template <uint32_t A>
bool add_pixel_vel_entry(gsp_t *c, Blocks &blk) { return add_pixel_vel_at(c, blk, A); }

bool add_pixel_rot_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace dcs;
    switch (at) {
    case ROT: break;
    case ROT_R: goto r;
    case ROT_NEXT: goto next;
    case ROT_ROW: goto row;
    case ROT_END: goto end;
    default: return false;
    }
    LEAF_BLK(ROT, 3);
    c->r[B1] = mov(c, DMACTRL);
    c->r[A3] = mov_ld(c, DCS_PAL, 0);
    if (!call_leaf(c, ROT_R, set_up_pal)) return false;
r:
    LEAF_BLK(ROT_R, 12);
    c->r[A5] = mov(c, 2 * 32);
    c->r[A14] = mov_ld(c, PAGE_ADDR + 0x10, 0);
    c->r[A10] = mov_ld(c, PAGE_ADDR, 0);
    c->r[A10] = gsp_sll(c, c->r[A10], 3);
    c->r[A14] = gsp_sll(c, c->r[A14], 12);
    c->r[A10] |= c->r[A14];
    c->z = c->r[A10] == 0;
    c->r[A10] = gsp_add(c, c->r[A10], 0x4C000u, 0);
    c->r[A9] = mov(c, 44);
    c->r[A13] = mov(c, 31);
    c->r[A4] = mov(c, 0x2000);
    c->r[A11] = mov(c, 0xFFFF8u);
    c->r[A12] = mov(c, DCS_BIT_TABLE);
    for (;;) {
    next:
        hit(p_dcs_rot);
        LEAF_BLK(ROT_NEXT, 11);                                     // NEXT_PIXEL_ROT
        for (int rr : {A7, A6, A2, A1, A0}) {                       // mmfm a12,a0,a1,a2,a6,a7
            c->r[rr] = gsp_rd(c, c->r[A12], 32);
            c->r[A12] += 32;
        }
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A2], 0);              // x velocity
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);              // x
        for (int rr : {A0, A1}) {                                   // mmtm a12,a0,a1
            c->r[A12] -= 32;
            gsp_wr(c, c->r[A12], 32, c->r[rr]);
        }
        c->r[A0] = gsp_sra(c, c->r[A0], 13);                        // sra 16-3
        c->r[A0] &= c->r[A11];
        c->z = c->r[A0] == 0;
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A10], 0);
        gsp_st(c, c->r[A0], 1, c->r[A7]);                           // 4 pixels, 2 rows
        gsp_st(c, c->r[A0] + 0x1000, 1, c->r[A6]);
        c->r[A12] = gsp_add(c, c->r[A12], c->r[A5], 0);
        if (--c->r[A13] != 0) continue;                             // dsjs a13,NEXT_PIXEL_ROT
    row:
        LEAF_BLK(ROT_ROW, 3);
        c->r[A10] = gsp_add(c, c->r[A10], c->r[A4], 0);
        c->r[A13] = mov(c, 31);
        if (--c->r[A9] == 0) break;                                 // dsjs a9,NEXT_PIXEL_ROT
    }
end:
    LEAF_BLK(ROT_END, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool add_pixel_rot_entry(gsp_t *c, Blocks &blk) { return add_pixel_rot_at(c, blk, A); }

// SCREEN.ASM RANDOMIZE_TABLES (a3 = a table of 1280 longs: the squares of the screen transition): for a2 = 1279
// down to 1, the entry a2 swapped with a random one in 0..a2 (RNDRNG0) - a shuffle. Every block is an entry.
namespace rtab {
constexpr uint32_t TOP = 0xFF9A6850u, NEXT = 0xFF9A6870u, R_RND = 0xFF9A68B0u, END = 0xFF9A6940u;
}
Probe p_rtab("RANDOMIZE_TABLES: a swap");
bool randomize_tables_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace rtab;
    switch (at) {
    case TOP: break;
    case NEXT: goto next;
    case R_RND: goto r_rnd;
    case END: goto end;
    default: return false;
    }
    LEAF_BLK(TOP, 1);
    c->r[A2] = mov(c, 1279);
    for (;;) {
    next:
        LEAF_BLK(NEXT, 2);                                          // RAND_NEXT_POINT
        c->r[A0] = mov(c, c->r[A2]);
        if (!call_leaf(c, R_RND, rndrng0)) return false;
    r_rnd:
        hit(p_rtab);
        LEAF_BLK(R_RND, 9);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A3], 0);
        c->r[A4] = mov(c, c->r[A2]);
        c->r[A4] = gsp_sll(c, c->r[A4], 5);
        c->r[A4] = gsp_add(c, c->r[A4], c->r[A3], 0);
        c->r[A14] = mov_ld(c, c->r[A0], 1);
        gsp_st(c, c->r[A0], 1, gsp_ld(c, c->r[A4], 1));            // move *a4,*a0,L
        gsp_st(c, c->r[A4], 1, c->r[A14]);
        if (--c->r[A2] == 0) break;                                 // dsjs a2,RAND_NEXT_POINT
    }
end:
    LEAF_BLK(END, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool randomize_tables_entry(gsp_t *c, Blocks &blk) { return randomize_tables_at(c, blk, A); }

// STRING.ASM print_string (a4 = message_buffer) / print_string2 (a4 = the text) / print_string2b (cursor and
// justification already set): each byte of the text - 0 ends it; 1 a new line (cursor y += the line spacing, the
// justification routine mess_justify called again: __blk28 #left_justify puts x back); 32 a space (x += its width);
// else the character's image (message_ascii[ch]; none: skipped) made an object at the cursor (BEGINOBJP: DMAWNZ |
// screen relative, z 20000, message_palette, mess_objid), x += its width (unless IGNORE_CHAR_WIDTH) + the spacing.
// BEGINOBJP and other justifications are native at the dispatcher; their returns are entries. Every block is one.
namespace ps28 {
constexpr uint32_t LJ = 0xFF8F0C30u, PS = 0xFF8F0CA0u, PS2 = 0xFF8F0CD0u, PS2B = 0xFF8F0D90u, NEXT = 0xFF8F0DA0u,
                   NL = 0xFF8F0E00u, NEWLINE = 0xFF8F0E30u, R_JUST = 0xFF8F0F30u, NONL = 0xFF8F0F60u,
                   SPACE = 0xFF8F0F90u, NOSP = 0xFF8F1040u, CHAR = 0xFF8F10B0u, R_OBJ = 0xFF8F1250u,
                   WIDTH = 0xFF8F12C0u, IGN = 0xFF8F12F0u, DONE = 0xFF8F1390u, BEGINOBJP = 0xFF804BC0u;
constexpr uint32_t MESS_CURSX = 0x011628F0u, CURSX2 = 0x01162900u, CURSY = 0x01162910u, SPACE_W = 0x01162920u,
                   SPACING = 0x01162930u, LINE_SP = 0x01162940u, OBJID = 0x01162950u, JUSTIFY = 0x01162960u,
                   ASCII = 0x011623B0u, PALETTE = 0x011623D0u, IGNORE_W = 0x011629C0u, BUFFER = 0x011623F0u;
constexpr int B0 = 16;
}
Probe p_ps_char("print_string: a character object"), p_ps_space("print_string: a space"),
    p_ps_line("print_string: a new line"), p_ps_none("print_string: a character with no image");
// __blk28 #left_justify: the cursor's x back to the line's start.
bool left_justify(gsp_t *c, Blocks &blk)
{
    using namespace ps28;
    LEAF_BLK(LJ, 3);
    c->r[A0] = mov_ld(c, MESS_CURSX, 0);
    gsp_st(c, CURSX2, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}
bool print_string_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace ps28;
    switch (at) {
    case PS: break;
    case PS2: goto ps2;
    case PS2B: goto ps2b;
    case NEXT: goto next;
    case NL: goto nl;
    case NEWLINE: goto newline;
    case R_JUST: goto r_just;
    case NONL: goto nonl;
    case SPACE: goto space;
    case NOSP: goto nosp;
    case CHAR: goto chr;
    case R_OBJ: goto r_obj;
    case WIDTH: goto width;
    case IGN: goto ign;
    case DONE: goto done;
    default: return false;
    }
    LEAF_BLK(PS, 1);
    c->r[A4] = mov(c, BUFFER);
ps2:
    LEAF_BLK(PS2, 4);
    c->r[A0] = mov(c, LJ);
    gsp_st(c, JUSTIFY, 1, c->r[A0]);
    c->r[A0] = mov_ld(c, MESS_CURSX, 0);
    gsp_st(c, CURSX2, 0, c->r[A0]);
ps2b:
    LEAF_BLK(PS2B, 1);
    c->r[A4] = gsp_sub(c, c->r[A4], 8, 0);
    for (;;) {
    next:
        LEAF_BLK(NEXT, 4);                                          // #next_char
        c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A4], 8), 8));    // movb *a4,a0
        c->r[A0] &= 0xFF;
        c->z = c->r[A0] == 0;
        if (c->z) break;
    nl:
        LEAF_BLK(NL, 2);
        gsp_sub(c, c->r[A0], 1, 0);
        if (!c->z) goto nonl;
    newline:
        hit(p_ps_line);
        LEAF_BLK(NEWLINE, 7);
        c->r[A0] = mov_ld(c, LINE_SP, 0);
        c->r[A1] = mov_ld(c, CURSY, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSY, 0, c->r[A1]);
        c->r[A0] = mov_ld(c, JUSTIFY, 1);
        c->r[A4] = gsp_add(c, c->r[A4], 8, 0);
        if (c->r[A0] == LJ) {                                       // call a0: the justification
            if (!call_leaf(c, R_JUST, left_justify)) return false;
        } else {
            call_original(c, c->r[A0], R_JUST);
            return false;
        }
    r_just:
        LEAF_BLK(R_JUST, 2);
        c->r[A4] = gsp_sub(c, c->r[A4], 8, 0);
        continue;
    nonl:
        LEAF_BLK(NONL, 2);                                          // #no_newline
        gsp_sub(c, c->r[A0], 32, 0);
        if (!c->z) goto nosp;
    space:
        hit(p_ps_space);
        LEAF_BLK(SPACE, 5);
        c->r[A0] = mov_ld(c, SPACE_W, 0);
        c->r[A1] = mov_ld(c, CURSX2, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSX2, 0, c->r[A1]);
        continue;
    nosp:
        LEAF_BLK(NOSP, 5);                                          // #no_space
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A1] = mov_ld(c, ASCII, 1);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
        c->r[A2] = mov_ld(c, c->r[A0], 1);
        if (c->z) {
            hit(p_ps_none);
            continue;
        }
    chr:
        hit(p_ps_char);
        LEAF_BLK(CHAR, 13);
        for (int r : {A4, A8}) {                                    // move a4 / a8,-*sp,1
            c->r[GSP_SP] -= c->fs[1];
            gsp_st(c, c->r[GSP_SP], 1, c->r[r]);
        }
        c->r[B0] = mov_ld(c, PALETTE, 1);
        c->r[A0] = mov_ld(c, CURSX2, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = mov_ld(c, CURSY, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        c->r[A3] = mov(c, 20000);
        c->r[A4] = mov(c, 0xA002);                                  // DMAWNZ | M_SCRNREL
        c->r[A5] = mov_ld(c, OBJID, 0);
        c->r[A6] = 0;                                               // clr
        c->z = 1;
        c->r[A7] = 0;
        c->z = 1;
        call_original(c, BEGINOBJP, R_OBJ);
        return false;
    r_obj:
        LEAF_BLK(R_OBJ, 3);
        c->r[A1] = mov_ld(c, CURSX2, 0);
        c->r[A0] = mov_ld(c, IGNORE_W, 0);
        if (!c->z) goto ign;
    width:
        LEAF_BLK(WIDTH, 2);
        c->r[A0] = mov_ld(c, c->r[A8] + 0x130, 0);                  // OSIZEX
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    ign:
        LEAF_BLK(IGN, 6);                                           // #IGNORE_IT
        c->r[A0] = mov_ld(c, SPACING, 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        gsp_st(c, CURSX2, 0, c->r[A1]);
        for (int r : {A8, A4}) {                                    // move *sp+,a8 / a4,1
            const uint32_t v = gsp_ld(c, c->r[GSP_SP], 1);
            c->r[GSP_SP] += c->fs[1];
            c->r[r] = mov(c, v);
        }
    }
done:
    LEAF_BLK(DONE, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool print_string_entry(gsp_t *c, Blocks &blk) { return print_string_at(c, blk, A); }

}  // namespace

bool register_misc_procs(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {{"DO_SET_IMAGES", DSI}, {"MOVE_BACK_OFF_SCREEN", MBO},
                                                      {"set_images", SET_IMAGES}, {"BGND_UD1", BGND_UD1},
                                                      {"octopus2", bc::OCTOPUS2},
                                                      {"switch_unstack", swu::TOP},
                                                      {"ROTATE_TEXT", rt::TOP},
                                                      {"COIN_LOOP", cl::LOOP}, {"plyr_strtb1", ps::B1}, {"plyr_strtb2", ps::B2}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("misc processes: not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {DSI, leaf_entry<do_set_images>},
        {DSI_R, leaf_entry<do_set_images_r>},
        {MBO, leaf_entry<move_back_off>},
        {MBO_R, leaf_entry<move_back_off_r>},
        {bc::LP, leaf_entry<button_code_entry<bc::LP>>},
        {bc::WAKE, leaf_entry<button_code_entry<bc::WAKE>>},
        {swu::TOP, leaf_entry<switch_unstack_entry<swu::TOP>>},
        {swu::MORE, leaf_entry<switch_unstack_entry<swu::MORE>>},
        {swu::R_GP, leaf_entry<switch_unstack_entry<swu::R_GP>>},
        {rt::TOP, leaf_entry<rotate_text_entry<rt::TOP>>},
        {rt::R_SLP, leaf_entry<rotate_text_entry<rt::R_SLP>>},
        {rt::R_WORK, leaf_entry<rotate_text_entry<rt::R_WORK>>},
        {rt::R_PUT, leaf_entry<rotate_text_entry<rt::R_PUT>>},
        {rt::R_DEL, leaf_entry<rotate_text_entry<rt::R_DEL>>},
        {rt::WORK, leaf_entry<rt_work>},
        {cl::LOOP, leaf_entry<coin_loop_entry<cl::LOOP>>},
        {cl::WAKE, leaf_entry<coin_loop_entry<cl::WAKE>>},
        {ps::B1, leaf_entry<plyr_start_entry<ps::B1>>},
        {ps::B2, leaf_entry<plyr_start_entry<ps::B2>>},
        {rt::PUT, leaf_entry<rt_put>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "misc process")) {
            error = "cannot register native misc processes";
            return false;
        }
    if (sym("__blk8#lp") != cw::LP || sym("__blk8#lp1") != cw::LP1 || sym("KILL_CRD") != cw::KILL_CRD ||
        sym("KILL_CRD2") != cw::KILL_CRD2) {
        error = "AUDIT.ASM's credits screen is not laid out as expected";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> cw_entries[] = {
        {cw::TOP, leaf_entry<credits_wait_entry<cw::TOP>>},       {cw::LP, leaf_entry<credits_wait_entry<cw::LP>>},
        {cw::WAKE, leaf_entry<credits_wait_entry<cw::WAKE>>},     {cw::R_GAB, leaf_entry<credits_wait_entry<cw::R_GAB>>},
        {cw::SND, leaf_entry<credits_wait_entry<cw::SND>>},       {cw::R_SND, leaf_entry<credits_wait_entry<cw::R_SND>>},
        {cw::KILL, leaf_entry<credits_wait_entry<cw::KILL>>},     {cw::NOB, leaf_entry<credits_wait_entry<cw::NOB>>},
        {cw::CK2, leaf_entry<credits_wait_entry<cw::CK2>>},       {cw::TOP1, leaf_entry<credits_wait_entry<cw::TOP1>>},
        {cw::LP1, leaf_entry<credits_wait_entry<cw::LP1>>},       {cw::WAKE1, leaf_entry<credits_wait_entry<cw::WAKE1>>},
        {cw::R_GAB1, leaf_entry<credits_wait_entry<cw::R_GAB1>>}, {cw::SND1, leaf_entry<credits_wait_entry<cw::SND1>>},
        {cw::R_SND1, leaf_entry<credits_wait_entry<cw::R_SND1>>}, {cw::NOB1, leaf_entry<credits_wait_entry<cw::NOB1>>},
    };
    for (const auto &[addr, fn] : cw_entries)
        if (!gsp_native_register(addr, 1, fn, "credits screen (AUDIT __blk8 #lp / #lp1)")) {
            error = "cannot register native credits screen";
            return false;
        }
    if (sym("FADE_MASTER_VOL") != fv::TOP || sym("NEXT_FADE") != fv::NEXT || sym("SET_LOWER_VOL") != fv::SLV ||
        sym("GET_ADJ") != fv::GET_ADJ || sym("SNDSND") != fv::SNDSND) {
        error = "DCSSOUND.ASM's volume fade is not laid out as expected";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> fv_entries[] = {
        {fv::TOP, leaf_entry<fade_vol_entry<fv::TOP>>},       {fv::R_ADJ, leaf_entry<fade_vol_entry<fv::R_ADJ>>},
        {fv::HI, leaf_entry<fade_vol_entry<fv::HI>>},         {fv::GOOD, leaf_entry<fade_vol_entry<fv::GOOD>>},
        {fv::BAD, leaf_entry<fade_vol_entry<fv::BAD>>},       {fv::OK, leaf_entry<fade_vol_entry<fv::OK>>},
        {fv::NEXT, leaf_entry<fade_vol_entry<fv::NEXT>>},     {fv::R_SLV1, leaf_entry<fade_vol_entry<fv::R_SLV1>>},
        {fv::R_SLP, leaf_entry<fade_vol_entry<fv::R_SLP>>},   {fv::LAST, leaf_entry<fade_vol_entry<fv::LAST>>},
        {fv::R_SLV2, leaf_entry<fade_vol_entry<fv::R_SLV2>>}, {fv::SLV, leaf_entry<set_lower_vol_entry<fv::SLV>>},
        {fv::SLV_R1, leaf_entry<set_lower_vol_entry<fv::SLV_R1>>},
    };
    for (const auto &[addr, fn] : fv_entries)
        if (!gsp_native_register(addr, 1, fn, "FADE_MASTER_VOL / SET_LOWER_VOL")) {
            error = "cannot register native volume fade";
            return false;
        }
    if (sym("ADD_PIXEL_VEL") != dcs::VEL || sym("NEXT_PIXEL_VEL") != dcs::VEL_NEXT || sym("SET_UP_PAL") != dcs::PAL ||
        sym("ADD_PIXEL_ROT") != dcs::ROT || sym("NEXT_PIXEL_ROT") != dcs::ROT_NEXT ||
        sym("DCS_BIT_TABLE") != dcs::DCS_BIT_TABLE || sym("DCS_PAL") != dcs::DCS_PAL || sym("page_addr") != dcs::PAGE_ADDR) {
        error = "ATTRACT.ASM's DCS logo pixels are not laid out as expected";
        return false;
    }
    using namespace dcs;
    const std::pair<uint32_t, gsp_native_fn> dcs_entries[] = {
        {PAL, leaf_entry<set_up_pal_entry<PAL>>},           {PAL_SET, leaf_entry<set_up_pal_entry<PAL_SET>>},
        {VEL, leaf_entry<add_pixel_vel_entry<VEL>>},        {VEL_R, leaf_entry<add_pixel_vel_entry<VEL_R>>},
        {VEL_NEXT, leaf_entry<add_pixel_vel_entry<VEL_NEXT>>}, {VEL_Y, leaf_entry<add_pixel_vel_entry<VEL_Y>>},
        {VEL_PLOT, leaf_entry<add_pixel_vel_entry<VEL_PLOT>>}, {VEL_DSJ, leaf_entry<add_pixel_vel_entry<VEL_DSJ>>},
        {VEL_END, leaf_entry<add_pixel_vel_entry<VEL_END>>}, {VEL_BOUNCE, leaf_entry<add_pixel_vel_entry<VEL_BOUNCE>>},
        {VEL_END2, leaf_entry<add_pixel_vel_entry<VEL_END2>>}, {ROT, leaf_entry<add_pixel_rot_entry<ROT>>},
        {ROT_R, leaf_entry<add_pixel_rot_entry<ROT_R>>},    {ROT_NEXT, leaf_entry<add_pixel_rot_entry<ROT_NEXT>>},
        {ROT_ROW, leaf_entry<add_pixel_rot_entry<ROT_ROW>>}, {ROT_END, leaf_entry<add_pixel_rot_entry<ROT_END>>},
    };
    for (const auto &[addr, fn] : dcs_entries)
        if (!gsp_native_register(addr, 1, fn, "DCS logo pixels (SET_UP_PAL / ADD_PIXEL_VEL / ADD_PIXEL_ROT)")) {
            error = "cannot register native DCS logo pixels";
            return false;
        }
    if (sym("RANDOMIZE_TABLES") != rtab::TOP || sym("RAND_NEXT_POINT") != rtab::NEXT) {
        error = "SCREEN.ASM's RANDOMIZE_TABLES is not laid out as expected";
        return false;
    }
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{rtab::TOP, leaf_entry<randomize_tables_entry<rtab::TOP>>},
                                   {rtab::NEXT, leaf_entry<randomize_tables_entry<rtab::NEXT>>},
                                   {rtab::R_RND, leaf_entry<randomize_tables_entry<rtab::R_RND>>},
                                   {rtab::END, leaf_entry<randomize_tables_entry<rtab::END>>}})
        if (!gsp_native_register(addr, 1, fn, "RANDOMIZE_TABLES")) {
            error = "cannot register native RANDOMIZE_TABLES";
            return false;
        }
    if (sym("print_string") != ps28::PS || sym("print_string2") != ps28::PS2 || sym("print_string2b") != ps28::PS2B ||
        sym("__blk28#next_char") != ps28::NEXT || sym("__blk28#no_space") != ps28::NOSP ||
        sym("__blk28#IGNORE_IT") != ps28::IGN || sym("__blk28#done") != ps28::DONE ||
        sym("__blk28#left_justify") != ps28::LJ || sym("BEGINOBJP") != ps28::BEGINOBJP ||
        sym("message_buffer") != ps28::BUFFER || sym("mess_justify") != ps28::JUSTIFY) {
        error = "STRING.ASM's print_string is not laid out as expected";
        return false;
    }
    {
        using namespace ps28;
        const std::pair<uint32_t, gsp_native_fn> ps_entries[] = {
            {LJ, leaf_entry<left_justify>},
            {PS, leaf_entry<print_string_entry<PS>>},           {PS2, leaf_entry<print_string_entry<PS2>>},
            {PS2B, leaf_entry<print_string_entry<PS2B>>},       {NEXT, leaf_entry<print_string_entry<NEXT>>},
            {NL, leaf_entry<print_string_entry<NL>>},           {NEWLINE, leaf_entry<print_string_entry<NEWLINE>>},
            {R_JUST, leaf_entry<print_string_entry<R_JUST>>},   {NONL, leaf_entry<print_string_entry<NONL>>},
            {SPACE, leaf_entry<print_string_entry<SPACE>>},     {NOSP, leaf_entry<print_string_entry<NOSP>>},
            {CHAR, leaf_entry<print_string_entry<CHAR>>},       {R_OBJ, leaf_entry<print_string_entry<R_OBJ>>},
            {WIDTH, leaf_entry<print_string_entry<WIDTH>>},     {IGN, leaf_entry<print_string_entry<IGN>>},
            {DONE, leaf_entry<print_string_entry<DONE>>},
        };
        for (const auto &[addr, fn] : ps_entries)
            if (!gsp_native_register(addr, 1, fn, "print_string (STRING.ASM __blk28)")) {
                error = "cannot register native print_string";
                return false;
            }
    }
    return true;
}

}  // namespace wwf::native
