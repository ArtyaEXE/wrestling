// Small shared routines:
//  - UTIL.ASM RNDPER (a0 per mille: C/Z for "random <= a0") and RNDRNGS / RNDRNG (a random number in a range); RAND
//    is stirred with HCOUNT and sp as RNDRNG0 does;
//  - DISPLAY.ASM GETOBJ (an object from OFREE; none: the original's nonelft) and BEGINOBJW (BEGINOBJ with world
//    coordinates: the world top-left added unless the object is 3D).
#include "native/native.h"

namespace wwf::native {

bool beginobj_leaf(gsp_t *c, Blocks &blk);

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0 };

constexpr uint32_t RNDPER = 0xFF80FE30u, RNDRNGS = 0xFF80FBF0u, RNDRNG = 0xFF80FC10u, GETOBJ = 0xFF803200u,
                   GETOBJ_NONE = 0xFF8032F0u, BEGINOBJW = 0xFF804450u;
constexpr uint32_t RAND_A = 0x0105C450u, HCOUNT_A = 0xC00001C0u, OFREE_A = 0x01000080u, WORLDTLX = 0x01000130u,
                   WORLDTLY = 0x01000150u;

Probe p_getobj_none("GETOBJ: none free (the original)");

// RAND = rl(rl(RAND, RAND), HCOUNT) + sp, into register r.
void stir(gsp_t *c, int r)
{
    c->r[r] = mov_ld(c, RAND_A, 1);
    c->r[r] = gsp_rl(c, c->r[r], c->r[r] & 31);
    c->r[A14] = in_word(c, kInHcount, HCOUNT_A);
    c->r[r] = gsp_rl(c, c->r[r], c->r[A14] & 31);
    c->r[r] = gsp_add(c, c->r[r], c->r[SP], 0);
    gsp_st(c, RAND_A, 1, c->r[r]);
}

bool rndper(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RNDPER, 11);
    stir(c, A1);
    c->r[A14] = mov(c, c->r[A0]);
    c->r[A0] = mov(c, 1000);
    gsp_mpyu(c, A1, A0);
    gsp_sub(c, c->r[A14], c->r[A0], 0);                             // cmp a0,a14
    leaf_rets(c);
    return true;
}

// RNDRNG: a0..a1 -> a0 = a random number in it. RNDRNGS: a0 -> -a0..a0.
bool rndrng_rest(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RNDRNG, 13);
    c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
    c->r[A1] = gsp_add(c, c->r[A1], 1, 0);
    c->r[B0] = mov(c, c->r[A0]);
    stir(c, A0);
    gsp_mpyu(c, A1, A0);
    c->r[A1] = mov(c, c->r[B0]);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
    leaf_rets(c);
    return true;
}
bool rndrngs(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RNDRNGS, 2);
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);                          // neg
    return rndrng_rest(c, blk);
}

bool getobj(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GETOBJ, 2);
    c->r[A0] = mov_ld(c, OFREE_A, 1);
    if (c->z) {
        hit(p_getobj_none);
        continue_original(c, GETOBJ_NONE);
        return false;
    }
    LEAF_BLK(0xFF803240u, 5);
    c->r[A1] = mov_ld(c, c->r[A0], 1);
    gsp_st(c, OFREE_A, 1, c->r[A1]);
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, c->r[A0] + 0x1A0, 1, c->r[A1]);                       // OPLINK
    gsp_st(c, c->r[A0] + 0x1C0, 1, c->r[A1]);                       // ODATA_p
    LEAF_BLK(0xFF8032D0u, 2);                                       // getox
    c->r[A0] = mov(c, c->r[A0]);
    leaf_rets(c);
    return true;
}

bool beginobjw(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BEGINOBJW, 4);
    c->r[A8] = mov_ld(c, WORLDTLX, 1);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A8], 0);
    c->z = !((c->r[A4] >> 8) & 1);                                  // B_3D
    if (c->z) {
        LEAF_BLK(0xFF8044B0u, 2);
        c->r[A8] = mov_ld(c, WORLDTLY, 1);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A8], 0);
    }
    return beginobj_leaf(c, blk);                                   // falls into BEGINOBJ
}

// LIFEBAR.ASM anyone_bucking: a wrestler bucking off (B_DO_BUCKOFF, new or not done yet) -> a0 = him, Z clear; none
// (or royal rumble): a0 = 0, Z set.
constexpr uint32_t ANYONE_BUCKING = 0xFF99AFD0u, ROYAL_RUMBLE = 0x011B4690u, PROCESS_PTRS = 0x010F2A60u;
bool anyone_bucking(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ANYONE_BUCKING, 2);
    c->r[A14] = mov_ld(c, ROYAL_RUMBLE, 0);
    if (c->z) {
        LEAF_BLK(0xFF99B010u, 2);
        c->r[A0] = mov(c, PROCESS_PTRS);
        c->r[A1] = mov(c, 7);                                       // NUM_WRES
        do {
            LEAF_BLK(0xFF99B060u, 2);                               // #lp
            c->r[A2] = mov_ld(c, c->r[A0], 1);
            c->r[A0] += c->fs[1];
            if (c->z) goto nxt;
            LEAF_BLK(0xFF99B080u, 3);
            c->r[A14] = mov_ld(c, c->r[A2] + 0xB50, 1);             // STATUS_FLAGS
            c->z = !((c->r[A14] >> 12) & 1);                        // B_DO_BUCKOFF
            if (c->z) goto nxt;
            LEAF_BLK(0xFF99B0C0u, 2);
            c->z = !((c->r[A14] >> 17) & 1);                        // B_NEW_BUCKOFF
            if (c->z) {
                LEAF_BLK(0xFF99B0E0u, 2);
                c->z = !((c->r[A14] >> 14) & 1);                    // B_DID_BUCKOFF
                if (!c->z) goto nxt;
            }
            LEAF_BLK(0xFF99B100u, 2);                               // #yes
            c->r[A0] = mov(c, c->r[A2]);
            leaf_rets(c);
            return true;
        nxt:
            LEAF_BLK(0xFF99B120u, 1);
        } while (--c->r[A1] != 0);
    }
    LEAF_BLK(0xFF99B130u, 2);                                       // #no
    c->r[A0] = 0;
    c->z = 1;
    leaf_rets(c);
    return true;
}

// DCSSOUND.ASM SMALL_RUN: one of 3 running sounds at random (RNDRNG0: the original's native entry, a continuation).
constexpr uint32_t SMALL_RUN = 0xFF8B5BA0u, SR_R_RND = 0xFF8B5BE0u, SR_RETS = 0xFF8B5C60u;
bool small_run_at(gsp_t *c, Blocks &blk, bool after)
{
    if (!after) {
        LEAF_BLK(SMALL_RUN, 2);
        c->r[A0] = 2;                                               // movk
        call_original(c, 0xFF80FD40u, SR_R_RND);                    // calla RNDRNG0
        return false;
    }
    LEAF_BLK(SR_R_RND, 4);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], 0xFF8B5CA0u, 0);                // small_run_sounds
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    if (!call_leaf(c, SR_RETS, triple_sound)) return false;
    LEAF_BLK(SR_RETS, 1);
    leaf_rets(c);
    return true;
}
bool small_run(gsp_t *c, Blocks &blk) { return small_run_at(c, blk, false); }
bool small_run_after(gsp_t *c, Blocks &blk) { return small_run_at(c, blk, true); }

// AWARD.ASM dufus_msg_off: a1 = message 1..32: its bit off in the player's dufus message flags (drones: nothing).
// Registers kept.
constexpr uint32_t DUFUS_MSG_OFF = 0xFF896520u, P1DUFUS = 0x01116C20u, P2DUFUS = 0x01116C40u;
bool dufus_msg_off(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(DUFUS_MSG_OFF, 4);
    push_regs(c, {A0, A2, A3});
    c->r[A2] = mov_ld(c, c->r[A13] + 0x580, 0);                     // PLYRNUM
    gsp_sub(c, c->r[A2], 2, 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF896590u, 3);
        c->r[A2] = mov(c, P1DUFUS);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A13] + 0x5B0, 8), 8));  // PLYR_SIDE
        if (!c->z) {
            LEAF_BLK(0xFF8965F0u, 1);
            c->r[A2] = mov(c, P2DUFUS);
        }
        LEAF_BLK(0xFF896620u, 6);
        c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
        c->r[A0] = mov_ld(c, c->r[A2], 1);
        c->r[A3] = 1;                                               // movk
        c->r[A3] = gsp_sll(c, c->r[A3], c->r[A1] & 31);
        c->r[A0] &= ~c->r[A3];
        c->z = c->r[A0] == 0;
        gsp_st(c, c->r[A2], 1, c->r[A0]);
    }
    LEAF_BLK(0xFF896680u, 2);                                       // #dmoff_exit
    pop_regs(c, {A3, A2, A0});
    leaf_rets(c);
    return true;
}

// WRESTLE2.ASM start_run_anim's ANI_CODE #setup_run: dufus message 1 off; the run direction (the stick's left /
// right, else facing; turned around at once if it is the other way); #dorun: in control (GETUP_TIME 0), run time
// and USR_VAR1 cleared, MOVE_DIR / FACING_DIR, the wrestler's run animation (change_anim1a), MODE_RUNNING (not when
// dead), DELAY_BUTNS 1.
constexpr uint32_t SETUP_RUN = 0xFF8405D0u, SR_R_DUFUS = 0xFF840620u, SR_R_ANIM = 0xFF840C30u,
                   RUN_ANIMS = 0xFF840D20u;
Probe p_setup_run("start_run_anim #setup_run");
bool setup_run_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SR_R_DUFUS) goto r_dufus;
    if (at == SR_R_ANIM) goto r_anim;
    hit(p_setup_run);
    LEAF_BLK(SETUP_RUN, 3);
    push_l(c, c->r[A1]);
    c->r[A1] = 1;                                                   // movk
    if (!call_leaf(c, SR_R_DUFUS, dufus_msg_off)) return false;
r_dufus:
    LEAF_BLK(SR_R_DUFUS, 4);
    c->r[A1] = pop_l(c);
    c->r[A0] = mov_ld(c, c->r[A13] + 0xBC0, 0);                     // STICK_VAL_CUR
    c->r[A0] &= 0xC;
    c->z = c->r[A0] == 0;
    if (c->z) {
        LEAF_BLK(0xFF840690u, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + 0x4C0, 0);                 // FACING_DIR
        c->r[A0] &= 0xC;
        c->z = c->r[A0] == 0;
    }
    LEAF_BLK(0xFF8406E0u, 4);                                       // #use_joy1
    c->r[A1] = mov_ld(c, c->r[A13] + 0x4C0, 0);
    c->r[A1] &= 0xC;
    c->z = c->r[A1] == 0;
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    if (!c->z) {
        LEAF_BLK(0xFF840750u, 5);
        c->r[A1] = mov_ld(c, c->r[A13] + 0x4C0, 0);
        c->r[A1] &= 3;
        c->z = c->r[A1] == 0;
        c->r[A0] |= c->r[A1];
        c->z = c->r[A0] == 0;
        gsp_st(c, c->r[A13] + 0x4D0, 0, c->r[A0]);                  // NEW_FACING_DIR
        gsp_st(c, c->r[A13] + 0x4C0, 0, c->r[A0]);
    }
    LEAF_BLK(0xFF8407F0u, 1);                                       // #ok1: jruc #dorun
    LEAF_BLK(0xFF840A50u, 2);                                       // #dorun
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A13] + 0x460, 0, c->r[A0]);                      // GETUP_TIME
    LEAF_BLK(0xFF840A80u, 4);                                       // #dorun_flung
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A13] + 0x850, 0, c->r[A0]);                      // USR_VAR1
    gsp_st(c, c->r[A13] + 0x7B0, 0, c->r[A0]);                      // RUN_TIME
    c->r[A0] = mov_ld(c, c->r[A13] + 0x4C0, 0);
    LEAF_BLK(0xFF840AF0u, 10);                                      // #ok
    gsp_st(c, c->r[A13] + 0x4B0, 0, c->r[A0]);                      // MOVE_DIR
    c->r[A1] = mov_ld(c, c->r[A13] + 0x4D0, 0);
    c->r[A1] &= 3;
    c->z = c->r[A1] == 0;
    c->r[A1] |= c->r[A0];
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A13] + 0x4C0, 0, c->r[A1]);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x590, 0);                     // WRESTLERNUM
    c->r[A0] = gsp_sll(c, c->r[A0], 5);
    c->r[A0] = gsp_add(c, c->r[A0], RUN_ANIMS, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    if (!call_leaf(c, SR_R_ANIM, change_anim1a)) return false;
r_anim:
    LEAF_BLK(SR_R_ANIM, 4);                                         // SETMODE RUNNING
    push_l(c, c->r[A0]);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x5C0, 0);                     // PLYRMODE
    gsp_sub(c, c->r[A0], 9, 0);                                     // MODE_DEAD
    if (!c->z) {
        LEAF_BLK(0xFF840C90u, 2);
        c->r[A0] = mov(c, 1);                                       // MODE_RUNNING
        gsp_st(c, c->r[A13] + 0x5C0, 0, c->r[A0]);
    }
    LEAF_BLK(0xFF840CD0u, 4);
    c->r[A0] = pop_l(c);
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, c->r[A13] + 0xAB0, 0, c->r[A0]);                      // DELAY_BUTNS
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool setup_run_entry(gsp_t *c, Blocks &blk) { return setup_run_at(c, blk, A); }

// WRESTLE2.ASM free_toss_check (ANI_CODE): MODE_STATUS on in ANIMODE when the closest opponent is less than 15 apart
// in z, or the block button is held; else off.
constexpr uint32_t FREE_TOSS_CHECK = 0xFF846B20u;
bool free_toss_check(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(FREE_TOSS_CHECK, 13);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x660, 0);                     // ANIMODE
    c->r[A0] |= 0x200;                                              // MODE_STATUS
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + 0x3A0, 0);                    // CLOSEST_NUM
    c->r[A14] = gsp_sll(c, c->r[A14], 5);
    c->r[A14] = gsp_add(c, c->r[A14], PROCESS_PTRS, 0);
    c->r[A14] = mov_ld(c, c->r[A14], 1);
    c->r[A14] = mov_ld(c, c->r[A14] + 0x140, 1);                    // OBJ_ZPOS
    c->r[A1] = mov_ld(c, c->r[A13] + 0x140, 1);
    c->r[A14] = gsp_sub(c, c->r[A14], c->r[A1], 0);
    c->r[A14] = abs_(c, c->r[A14]);
    c->r[A14] = gsp_srl(c, c->r[A14], 16);
    gsp_sub(c, c->r[A14], 15, 0);
    if (!is_lt(c)) {
        LEAF_BLK(0xFF846C80u, 3);
        c->r[A14] = mov_ld(c, c->r[A13] + 0xB90, 0);                // BUT_VAL_CUR
        gsp_sub(c, c->r[A14], 2, 0);                                // PLAYER_BLOCK_VAL
        if (!c->z) {
            LEAF_BLK(0xFF846CD0u, 1);
            c->r[A0] &= ~0x200u;
            c->z = c->r[A0] == 0;
        }
    }
    LEAF_BLK(0xFF846D00u, 2);                                       // #set
    gsp_st(c, c->r[A13] + 0x660, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}

// DNKSEQ1.ASM fix_bnc_flip (ANI_CODE): face the middle of the ring (flipped on its left half).
constexpr uint32_t FIX_BNC_FLIP = 0xFFAF1560u;
bool fix_bnc_flip(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(FIX_BNC_FLIP, 3);
    c->r[A14] = mov_ld(c, c->r[A13] + 0x110, 0);                    // OBJ_XPOSINT
    gsp_sub(c, c->r[A14], 0x432, 0);                                // RING_X_CENTER
    const bool left = is_lt(c);
    LEAF_BLK(left ? 0xFFAF1630u : 0xFFAF15B0u, 4);
    c->r[A14] = mov_ld(c, c->r[A13] + 0x780, 0);                    // OBJ_CONTROL
    if (left)
        c->r[A14] |= 0x10;                                          // M_FLIPH
    else
        c->r[A14] &= ~0x10u;
    c->z = c->r[A14] == 0;
    gsp_st(c, c->r[A13] + 0x780, 0, c->r[A14]);
    leaf_rets(c);
    return true;
}

// DCSSOUND.ASM MAYBE_BOUNCE_ROPE (ANI_CODE): one time in 11, "into the ropes" (IF_SILENT_ADD_VOICE: the original's).
constexpr uint32_t MAYBE_BOUNCE_ROPE = 0xFF8B7BE0u, MBR_R_RND = 0xFF8B7C20u, MBR_DONE = 0xFF8B7C90u,
                   IF_SILENT_ADD_VOICE = 0xFF8AFAC0u;
bool maybe_bounce_rope_at(gsp_t *c, Blocks &blk, bool after)
{
    if (!after) {
        LEAF_BLK(MAYBE_BOUNCE_ROPE, 2);
        c->r[A0] = 10;                                              // movk
        if (!call_leaf(c, MBR_R_RND, rndrng0)) return false;
    }
    LEAF_BLK(MBR_R_RND, 2);
    c->r[A0] = mov(c, c->r[A0]);
    if (c->z) {
        LEAF_BLK(0xFF8B7C40u, 2);
        c->r[A0] = mov(c, 0x15B);                                   // INTO_THE_ROPES
        call_original(c, IF_SILENT_ADD_VOICE, MBR_DONE);
        return false;
    }
    LEAF_BLK(MBR_DONE, 1);
    leaf_rets(c);
    return true;
}
bool maybe_bounce_rope(gsp_t *c, Blocks &blk) { return maybe_bounce_rope_at(c, blk, false); }
bool maybe_bounce_rope_after(gsp_t *c, Blocks &blk) { return maybe_bounce_rope_at(c, blk, true); }
bool plain_rets(gsp_t *c, Blocks &blk, uint32_t a)
{
    LEAF_BLK(a, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool rets_entry(gsp_t *c, Blocks &blk) { return plain_rets(c, blk, A); }

// choose_2or4 (ANI_CODE in HRTSEQ4 / RZRSEQ4 / SHNSEQ4 / YOKSEQ4, laid out alike): MODE_STATUS on unless facing up.
template <uint32_t B>
bool choose_2or4(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(B, 5);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x660, 0);                     // ANIMODE
    c->r[A0] &= ~0x200u;                                            // MODE_STATUS
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + 0x4D0, 0);                    // NEW_FACING_DIR
    c->z = !(c->r[A14] & 1);                                        // MOVE_UP_BIT
    if (c->z) {
        LEAF_BLK(B + 0x90, 1);
        c->r[A0] |= 0x200;
        c->z = c->r[A0] == 0;
    }
    LEAF_BLK(B + 0xC0, 2);
    gsp_st(c, c->r[A13] + 0x660, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}

// DCSSOUND.ASM HIT_THE_MAT (ANI_CODE): the thud (0C1h), then one of 3 mat sounds at random (MAT_HITS).
constexpr uint32_t HIT_THE_MAT = 0xFF8B5980u, HM_R1 = 0xFF8B59D0u, HM_R_RND = 0xFF8B5A10u, HM_RETS = 0xFF8B5A90u,
                   MAT_HITS = 0xFF8B5AA0u;
bool hit_the_mat_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == HM_R1) goto r1;
    if (at == HM_R_RND) goto r_rnd;
    LEAF_BLK(HIT_THE_MAT, 2);
    c->r[A0] = mov(c, 0xC1);
    if (!call_leaf(c, HM_R1, triple_sound)) return false;
r1:
    LEAF_BLK(HM_R1, 2);
    c->r[A0] = 2;                                                   // movk
    if (!call_leaf(c, HM_R_RND, rndrng0)) return false;
r_rnd:
    LEAF_BLK(HM_R_RND, 3);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], MAT_HITS, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    LEAF_BLK(0xFF8B5A60u, 1);                                       // #hm_snd
    if (!call_leaf(c, HM_RETS, triple_sound)) return false;
    LEAF_BLK(HM_RETS, 1);
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool hit_the_mat_entry(gsp_t *c, Blocks &blk) { return hit_the_mat_at(c, blk, A); }

// DCSSOUND.ASM WALK_SOUND: step sound 46h or 47h (HCOUNT's low bit).
constexpr uint32_t WALK_SOUND_A = 0xFF8B6F20u, WS_RETS = 0xFF8B6FE0u;
bool walk_sound(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(WALK_SOUND_A, 4);
    c->r[A0] = mov(c, 0x46);
    c->r[A1] = in_word(c, kInHcount, 0xC00001C0u);                           // HCOUNT
    c->r[A1] = gsp_srl(c, c->r[A1], 1);
    if (c->c) {
        LEAF_BLK(0xFF8B6F90u, 1);
        c->r[A0] = mov(c, 0x47);
    }
    LEAF_BLK(0xFF8B6FB0u, 1);                                       // WALK_SET
    if (!call_leaf(c, WS_RETS, triple_sound)) return false;
    LEAF_BLK(WS_RETS, 1);
    leaf_rets(c);
    return true;
}

// WRESTLE.ASM get_<button>_dtime: a0 = player -> a0 = how long that button was held (its table, a word per player).
template <uint32_t ENTRY, uint32_t TABLE>
bool get_dtime(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ENTRY, 4);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A0] = gsp_add(c, c->r[A0], TABLE, 0);
    c->r[A0] = mov_ld(c, c->r[A0], 0);
    leaf_rets(c);
    return true;
}

// DNKSEQ3.ASM spunch_delay (ANI_CODE): two super punches within 2 seconds (in a 1-on-1 match, or 3 humans) keep
// MODE_STATUS on; else off. LAST_SPUNCH = now.
constexpr uint32_t SPUNCH_DELAY = 0xFFB27EC0u;
bool spunch_delay(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SPUNCH_DELAY, 2);
    c->r[A0] = mov_ld(c, ROYAL_RUMBLE, 0);
    if (!c->z) goto ok;
    LEAF_BLK(0xFFB27F00u, 3);
    c->r[A0] = mov_ld(c, 0x010F2260u, 0);                           // PSTATUS
    c->r[A0] = gsp_sub(c, c->r[A0], 3, 0);
    if (!c->z) {
        LEAF_BLK(0xFFB27F50u, 3);
        c->r[A0] = mov_ld(c, 0x011B46E0u, 0);                       // NUM_OPPS
        c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
        if (!c->z) goto ok;
    }
    LEAF_BLK(0xFFB27FA0u, 6);                                       // #cont
    c->r[A14] = mov_ld(c, c->r[A13] + 0xE10, 1);                    // LAST_SPUNCH
    c->r[A0] = mov_ld(c, 0x010F22A0u, 1);                           // PCNT
    gsp_st(c, c->r[A13] + 0xE10, 1, c->r[A0]);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A14], 0);
    gsp_sub(c, c->r[A0], 120, 0);
    if (is_ge(c)) goto ok;
    LEAF_BLK(0xFFB28050u, 4);
    c->r[A1] = mov_ld(c, c->r[A13] + 0x660, 0);
    c->r[A1] |= 0x200;
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A13] + 0x660, 0, c->r[A1]);
    leaf_rets(c);
    return true;
ok:
    LEAF_BLK(0xFFB280D0u, 4);
    c->r[A1] = mov_ld(c, c->r[A13] + 0x660, 0);
    c->r[A1] &= ~0x200u;
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A13] + 0x660, 0, c->r[A1]);
    leaf_rets(c);
    return true;
}

// SPECIAL.ASM #bat_bounce (SP_HITGND_CODE): falling below the ground: back on it, y speed 0.
constexpr uint32_t BAT_BOUNCE = 0xFF865C70u;
bool bat_bounce(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BAT_BOUNCE, 2);
    c->r[A0] = mov_ld(c, c->r[A13] + 0x3C0, 1);                     // SP_OBJ_YVEL
    if (!is_p(c)) {
        LEAF_BLK(0xFF865CA0u, 4);
        c->r[A1] = mov_ld(c, c->r[A13] + 0x120, 1);                 // SP_OBJ_YPOS
        c->r[A14] = mov_ld(c, c->r[A13] + 0x360, 1);                // SP_GROUND_Y
        gsp_sub(c, c->r[A14], c->r[A1], 0);
        if (!is_le(c)) {
            LEAF_BLK(0xFF865D00u, 3);
            gsp_st(c, c->r[A13] + 0x120, 1, c->r[A14]);
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, c->r[A13] + 0x3C0, 1, c->r[A0]);
        }
    }
    LEAF_BLK(0xFF865D50u, 1);                                       // #ok
    leaf_rets(c);
    return true;
}

// MPROC.ASM EXISTP: a0 = process id, a1 = mask -> a0 = the first active process (not a13) whose id matches under the
// mask, or 0 (Z). a1, a2, a4 kept.
constexpr uint32_t EXISTP = 0xFF819800u, ACTIVE = 0x01000000u;
Probe p_existp_yes("EXISTP: found"), p_existp_no("EXISTP: none");
bool existp(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(EXISTP, 4);
    push_regs(c, {A1, A2, A4});
    c->r[A0] = mov(c, gsp_sext(c->r[A0], c->fs[0]));
    c->r[A0] &= c->r[A1];
    c->z = c->r[A0] == 0;
    c->r[A2] = mov(c, ACTIVE);
    for (;;) {
        LEAF_BLK(0xFF819870u, 2);                                   // #lp
        c->r[A2] = mov_ld(c, c->r[A2], 1);
        if (c->z) break;
        LEAF_BLK(0xFF819890u, 4);
        c->r[A4] = mov_ld(c, c->r[A2] + 0x20, 0);                   // PROCID
        c->r[A4] &= c->r[A1];
        c->z = c->r[A4] == 0;
        gsp_sub(c, c->r[A4], c->r[A0], 0);
        if (!c->z) continue;
        LEAF_BLK(0xFF8198E0u, 2);
        gsp_sub(c, c->r[A13], c->r[A2], 0);
        if (!c->z) break;
    }
    hit(c->r[A2] ? p_existp_yes : p_existp_no);
    LEAF_BLK(0xFF819900u, 3);                                       // #x
    c->r[A0] = mov(c, c->r[A2]);
    pop_regs(c, {A4, A2, A1});
    leaf_rets(c);
    return true;
}

// DCSSOUND.ASM CROWD_DUMMY: a process that only marks a crowd sound as playing (crowd_dummy_exists) for a9 ticks.
constexpr uint32_t CROWD_DUMMY = 0xFF8B0E70u, CD_WAKE = 0xFF8B0EF0u, CROWD_DUMMY_EXISTS = 0x01117230u,
                   PRCSLP_U = 0xFF818480u, SUCIDE_U = 0xFF8185E0u;
bool crowd_dummy(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CROWD_DUMMY, 4);
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, CROWD_DUMMY_EXISTS, 0, c->r[A0]);
    c->r[A0] = mov(c, c->r[A9]);
    call_original(c, PRCSLP_U, CD_WAKE);
    return false;
}
bool crowd_dummy_wake(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(CD_WAKE, 3);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, CROWD_DUMMY_EXISTS, 0, c->r[A0]);
    c->pc = SUCIDE_U;
    return false;
}

}  // namespace

bool register_util_misc(const SymbolLookup &sym, std::string &error)
{
    if (sym("RAND") != RAND_A || sym("OFREE") != OFREE_A || sym("WORLDTLX") != WORLDTLX) {
        error = "UTIL / DISPLAY not laid out as expected (RNDPER / GETOBJ)";
        return false;
    }
    return register_leaves(sym, error, {{"RNDPER", RNDPER, leaf_entry<rndper>},
                                        {"RNDRNGS", RNDRNGS, leaf_entry<rndrngs>},
                                        {"RNDRNG", RNDRNG, leaf_entry<rndrng_rest>},
                                        {"GETOBJ", GETOBJ, leaf_entry<getobj>},
                                        {"BEGINOBJW", BEGINOBJW, leaf_entry<beginobjw>},
                                        {"anyone_bucking", ANYONE_BUCKING, leaf_entry<anyone_bucking>},
                                        {"SMALL_RUN", SMALL_RUN, leaf_entry<small_run>},
                                        {"dufus_msg_off", DUFUS_MSG_OFF, leaf_entry<dufus_msg_off>},
                                        {"free_toss_check", FREE_TOSS_CHECK, leaf_entry<free_toss_check>},
                                        {"WALK_SOUND", WALK_SOUND_A, leaf_entry<walk_sound>},
                                        {"EXISTP", EXISTP, leaf_entry<existp>},
                                        {"spunch_delay", SPUNCH_DELAY, leaf_entry<spunch_delay>},
                                        {"get_block_dtime", 0xFF82D250u, leaf_entry<get_dtime<0xFF82D250u, 0x0110A940u>>},
                                        {"get_powerp_dtime", 0xFF82D2B0u, leaf_entry<get_dtime<0xFF82D2B0u, 0x0110A9B0u>>},
                                        {"get_kick_dtime", 0xFF82D370u, leaf_entry<get_dtime<0xFF82D370u, 0x0110AA20u>>},
                                        {"get_powerk_dtime", 0xFF82D3D0u, leaf_entry<get_dtime<0xFF82D3D0u, 0x0110AA90u>>},
                                        {"fix_bnc_flip", FIX_BNC_FLIP, leaf_entry<fix_bnc_flip>},
                                        {"MAYBE_BOUNCE_ROPE", MAYBE_BOUNCE_ROPE, leaf_entry<maybe_bounce_rope>},
                                        {"__blk373#setup_run", SETUP_RUN, leaf_entry<setup_run_entry<SETUP_RUN>>}}) &&
           gsp_native_register(CROWD_DUMMY, 1, leaf_entry<crowd_dummy>, "CROWD_DUMMY") &&
           gsp_native_register(BAT_BOUNCE, 1, leaf_entry<bat_bounce>, "#bat_bounce") &&
           gsp_native_register(HIT_THE_MAT, 1, leaf_entry<hit_the_mat_entry<HIT_THE_MAT>>, "HIT_THE_MAT") &&
           gsp_native_register(HM_R1, 1, leaf_entry<hit_the_mat_entry<HM_R1>>, "HIT_THE_MAT@after triple_sound") &&
           gsp_native_register(HM_R_RND, 1, leaf_entry<hit_the_mat_entry<HM_R_RND>>, "HIT_THE_MAT@after RNDRNG0") &&
           gsp_native_register(0xFFB6AD10u, 1, leaf_entry<choose_2or4<0xFFB6AD10u>>, "choose_2or4 (HRTSEQ4)") &&
           gsp_native_register(0xFFBF1050u, 1, leaf_entry<choose_2or4<0xFFBF1050u>>, "choose_2or4 (RZRSEQ4)") &&
           gsp_native_register(0xFFC352F0u, 1, leaf_entry<choose_2or4<0xFFC352F0u>>, "choose_2or4 (SHNSEQ4)") &&
           gsp_native_register(0xFFCBDD50u, 1, leaf_entry<choose_2or4<0xFFCBDD50u>>, "choose_2or4 (YOKSEQ4)") &&
           gsp_native_register(MBR_R_RND, 1, leaf_entry<maybe_bounce_rope_after>, "MAYBE_BOUNCE_ROPE@after RNDRNG0") &&
           gsp_native_register(MBR_DONE, 1, leaf_entry<rets_entry<MBR_DONE>>, "MAYBE_BOUNCE_ROPE: rets") &&
           gsp_native_register(0xFF856140u, 1, leaf_entry<rets_entry<0xFF856140u>>, "change_anim1a: rets") &&
           gsp_native_register(CD_WAKE, 1, leaf_entry<crowd_dummy_wake>, "CROWD_DUMMY@wake") &&
           gsp_native_register(SR_R_DUFUS, 1, leaf_entry<setup_run_entry<SR_R_DUFUS>>, "#setup_run@after dufus_msg_off") &&
           gsp_native_register(SR_R_ANIM, 1, leaf_entry<setup_run_entry<SR_R_ANIM>>, "#setup_run@after change_anim1a") &&
           gsp_native_register(SR_R_RND, 1, leaf_entry<small_run_after>, "SMALL_RUN@after RNDRNG0");
}

}  // namespace wwf::native
