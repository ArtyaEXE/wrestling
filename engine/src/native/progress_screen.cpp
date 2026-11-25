// PROGRESS.ASM / SCREEN.ASM: the progress (match ladder) screen.
//  - dma_it_out: one image onto the DMA queue (a4) - offset by b2 - and the DMA started if idle (trap 1: the DMA
//    interrupt; #dmaok is a native entry after it);
//  - BLAST_OUT_PROGRESS_TRANS (WHICH_SCREEN): the screen's blocks (PROG_BLOC_START, 54 of them) that are shown
//    (a size, a negative control) onto the queue, shaken by SCREEN_SHAKE;
//  - MOVE_BITS: a flying chip falls (gravity), steps its animation, dies off the bottom (SUCIDE).
#include "native/native.h"

#include <initializer_list>

#include <utility>

namespace wwf::native {

namespace {

enum Reg {
    A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP,
    B0, B1, B2, B3, B4, B5, B6, B7, B8, B9, B10, B11, B12, B13
};

constexpr uint32_t DMA_IT_OUT = 0xFF9A6AC0u, DIO_DMAOK = 0xFF9A6BE0u, DIO_NXT = 0xFF9A6BF0u, BLAST = 0xFF9AFF00u,
                   BLAST_NEXT = 0xFF9AFF80u, IGNORE_BLOCK = 0xFF9B0090u, MOVE_BITS = 0xFF9AC210u,
                   PRCLSP_A = 0xFF818490u, SUCIDE_A = 0xFF8185E0u;
constexpr uint32_t INTENB1 = 0xC0000111u, PROG_BLOC_START = 0x011B48B0u, SCREEN_SHAKE = 0x011B46C0u;
constexpr uint32_t BITS_ADDR = 0x120, BITS_ANIM = 0x140, BITS_DELAY = 0x160, B_SAG = 0x20, B_DAG = 0x40, ISAG = 0x40;

Probe p_dio("dma_it_out"), p_dio_start("dma_it_out: DMA started (trap 1)"),
    p_blast("BLAST_OUT_PROGRESS_TRANS: a block out"), p_bits("MOVE_BITS: a tick"),
    p_bits_anim("MOVE_BITS: the next frame"), p_bits_kill("MOVE_BITS: off the bottom");

// dma_it_out from its entry or #dmaok (back from the DMA interrupt).
bool dma_it_out_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == DIO_DMAOK) goto dmaok;
    hit(p_dio);
    LEAF_BLK(DMA_IT_OUT, 5);
    c->r[A1] = mov(c, c->r[B2]);
    c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
    for (int r : {A5, A8, A9, A10, A11, A12}) {                     // mmtm a4,a5,a8,a9,a10,a11,a12
        c->r[A4] -= 32;
        gsp_wr(c, c->r[A4], 32, c->r[r]);
    }
    c->r[B13] = gsp_add(c, c->r[B13], 1, 0);
    if (!is_gt(c)) {
        LEAF_BLK(0xFF9A6B20u, 7);
        c->st_rest &= ~GSP_ST_IE;                                   // dint
        c->fs[0] = 1;
        c->fe[0] = 0;
        c->r[A1] = 1;                                               // movk
        gsp_st(c, INTENB1, 0, c->r[A1]);
        c->fs[0] = 16;
        c->fe[0] = 1;
        c->r[B0] = mov_ld(c, c->r[B11], 0);
        if (!c->n) {
            LEAF_BLK(0xFF9A6BB0u, 2);
            c->r[B13] = mov(c, c->r[B13]);
            if (!c->n) {
                hit(p_dio_start);
                LEAF_BLK(0xFF9A6BD0u, 1);
                if (!dma_trap(c, blk, DIO_DMAOK)) return false;
            }
        }
    dmaok:
        LEAF_BLK(DIO_DMAOK, 1);                                     // #dmaok
        c->st_rest |= GSP_ST_IE;                                    // eint
    }
    LEAF_BLK(DIO_NXT, 1);                                           // #nxt
    leaf_rets(c);
    return true;
}
bool dma_it_out(gsp_t *c, Blocks &blk)
{
    return dma_it_out_at(c, blk, DMA_IT_OUT);
}

// BLAST_OUT_PROGRESS_TRANS from its entry, BLAST_NEXT_BLOC or IGNORE_BLOCK (a stop / after dma_it_out).
bool blast_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == IGNORE_BLOCK) goto ignore;
    if (at == BLAST) {
        LEAF_BLK(BLAST, 3);
        c->r[A0] = mov(c, 0x36);                                    // BLOC_TOTAL+BITS_TOTAL
        c->r[A5] = mov(c, 0x01000100u);
        c->r[A2] = mov(c, PROG_BLOC_START);
    }
    for (;;) {
        LEAF_BLK(BLAST_NEXT, 4);                                    // BLAST_NEXT_BLOC
        for (int r : {A12, A11, A10, A9, A8}) {                     // mmfm a2,a8,a9,a10,a11,a12
            c->r[r] = gsp_rd(c, c->r[A2], 32);
            c->r[A2] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], 0x20, 0);
        c->r[A11] = mov(c, c->r[A11]);
        if (!c->z) {
            LEAF_BLK(0xFF9AFFE0u, 2);
            c->r[A12] = mov(c, c->r[A12]);
            if (c->n) {
                hit(p_blast);
                LEAF_BLK(0xFF9B0000u, 4);
                c->r[A1] = mov_ld(c, SCREEN_SHAKE, 1);
                c->r[A10] = gsp_add(c, c->r[A10], c->r[A1], 0);
                c->r[A8] = mov_ld(c, c->r[A8] + 0x20, 0);           // P_DMA_PAL_VAL
                if (!call_leaf(c, IGNORE_BLOCK, dma_it_out)) return false;
            }
        }
    ignore:
        LEAF_BLK(IGNORE_BLOCK, 1);                                  // IGNORE_BLOCK: dsjs
        if (--c->r[A0] == 0) break;
    }
    LEAF_BLK(0xFF9B00A0u, 1);
    leaf_rets(c);
    return true;
}

bool move_bits(gsp_t *c, Blocks &blk)
{
    hit(p_bits);
    LEAF_BLK(MOVE_BITS, 5);
    c->r[A2] = mov_ld(c, c->r[A13] + BITS_ADDR, 1);
    c->r[A9] = gsp_add(c, c->r[A9], 0x5000, 0);                     // GRAVITY-3000H
    c->r[A8] = gsp_add(c, c->r[A8], c->r[A9], 0);
    gsp_sub(c, c->r[A8], 0x00FF0000u, 0);
    if (is_ge(c)) {
        hit(p_bits_kill);
        LEAF_BLK(0xFF9AC520u, 3);                                   // KILL_BIT
        c->r[A0] = 0;
        c->z = 1;
        gsp_st(c, c->r[A2] + B_SAG, 1, c->r[A0]);
        c->pc = SUCIDE_A;                                           // DIE
        return false;
    }
    LEAF_BLK(0xFF9AC2A0u, 8);
    c->r[A10] = gsp_add(c, c->r[A10], c->r[A11], 0);
    c->r[A1] = mov(c, c->r[A10]);
    c->r[A1] = gsp_srl(c, c->r[A1], 16);
    c->r[A1] = (c->r[A1] & 0xFFFFu) | (c->r[A8] & 0xFFFF0000u);     // movy
    gsp_st(c, c->r[A2] + B_DAG, 1, c->r[A1]);
    c->r[A1] = mov_ld(c, c->r[A13] + BITS_DELAY, 0);
    c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
    if (!c->z) {
        LEAF_BLK(0xFF9AC340u, 4);
        gsp_st(c, c->r[A13] + BITS_DELAY, 0, c->r[A1]);
    } else {
        hit(p_bits_anim);
        LEAF_BLK(0xFF9AC3D0u, 1);                                   // WE_ANIM_SPARK
        c->r[A1] = mov_ld(c, c->r[A13] + BITS_ANIM, 1);
        for (;;) {
            LEAF_BLK(0xFF9AC3F0u, 2);                               // JUMP_BACK
            c->r[A14] = mov_ld(c, c->r[A1], 0);
            c->r[A1] += c->fs[0];
            if (!c->n) break;
            LEAF_BLK(0xFF9AC500u, 2);                               // SPARK_ANIM_JUMP
            const uint32_t t = gsp_ld(c, c->r[A1], 1);
            c->r[A1] += c->fs[1];
            c->r[A1] = mov(c, t);
        }
        LEAF_BLK(0xFF9AC410u, 7);
        gsp_st(c, c->r[A13] + BITS_DELAY, 0, c->r[A14]);
        c->r[A14] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        gsp_st(c, c->r[A2] + B_SAG, 1, gsp_ld(c, c->r[A14] + ISAG, 1));
        gsp_st(c, c->r[A13] + BITS_ANIM, 1, c->r[A1]);
    }
    c->r[A0] = 1;                                                   // SLOOP 1,MOVE_BITS
    c->r[A7] = mov(c, MOVE_BITS);
    c->pc = PRCLSP_A;
    return false;
}

// ANIBOBJ_B: object a8 shows image a0 (a background object no more: M_BOBJ cleared), its flip bits kept. A bad image
// (below ROM): the original's #anierr.
constexpr uint32_t ANIBOBJ_B = 0xFF9B1800u, ANIERR = 0xFF9B1AB0u, ROM_A = 0x07800000u;
bool anibobj_b(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ANIBOBJ_B, 7);
    c->r[A1] = mov_ld(c, c->r[A8] + 0xE0, 0);                       // OFLAGS
    c->r[A1] &= 0xBFFF;                                             // ~M_BOBJ
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A8] + 0xE0, 0, c->r[A1]);
    c->r[A1] = mov_ld(c, c->r[A8] + 0xF0, 0);                       // OCTRL
    push_regs(c, {A2, A3, A4, A5});
    gsp_sub(c, c->r[A0], ROM_A, 0);
    if (c->c) {
        continue_original(c, ANIERR);
        return false;
    }
    LEAF_BLK(0xFF9B18F0u, 13);
    c->r[A4] = mov_ld(c, c->r[A0] + 0x20, 0);                       // IANIOFFX
    gsp_st(c, c->r[A8] + 0x220, 0, c->r[A4]);                       // ODXOFF
    c->r[A4] = mov_ld(c, c->r[A0] + 0x30, 0);                       // IANIOFFY
    gsp_st(c, c->r[A8] + 0x230, 0, c->r[A4]);                       // ODYOFF
    c->r[A2] = mov(c, c->r[A0]);
    c->r[A3] = mov(c, c->r[A1]);
    gsp_st(c, c->r[A8] + 0x170, 1, c->r[A2]);                       // OIMG
    gsp_st(c, c->r[A8] + 0x130, 1, gsp_ld(c, c->r[A2], 1));         // OSIZE
    gsp_st(c, c->r[A8] + 0x110, 1, gsp_ld(c, c->r[A2] + 0x40, 1));  // OSAG
    gsp_wr(c, c->r[A8] + 0xF7, 8, gsp_sext(gsp_rd(c, c->r[A2] + 0x67, 8), 8));
    c->fs[0] = 6;
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A3]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    LEAF_BLK(0xFF9B1A80u, 2);
    pop_regs(c, {A5, A4, A3, A2});
    leaf_rets(c);
    return true;
}

// ANIM_CROWD (a JSRP subprocess): each tick (SLEEPK 1) animate_back on PDATA (native at the dispatcher, a native
// continuation after it); a new frame: ANIBOBJ_B. Its end (negative): the original's RETP.
constexpr uint32_t AC = 0xFF9B16A0u, AC_WAKE = 0xFF9B16E0u, AC_R_ANIM = 0xFF9B1740u, AC_R_OBJ = 0xFF9B17C0u,
                   AC_EXIT = 0xFF9B17D0u, ANIMATE_BACK = 0xFFCD3E00u;
Probe p_ac("ANIM_CROWD: a tick"), p_ac_frame("ANIM_CROWD: a new frame"), p_ac_end("ANIM_CROWD: the end (the original)");
bool anim_crowd_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case AC: break;
    case AC_WAKE: goto wake;
    case AC_R_ANIM: goto r_anim;
    case AC_R_OBJ:
        LEAF_BLK(AC_R_OBJ, 1);                                      // jruc ANIM_CROWD
        break;
    case AC_EXIT: {
        LEAF_BLK(AC_EXIT, 2);                                       // EXIT_ANIM_CROWD: RETP
        const uint32_t t = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
        c->r[A7] = ANIBOBJ_B;
        c->pc = t;
        return false;
    }
    default: return false;
    }
loop:
    LEAF_BLK(AC, 2);                                                // SLEEPK 1
    c->r[A0] = 1;
    call_original(c, 0xFF818480u, AC_WAKE);                         // calla PRCSLP
    return false;
wake:
    hit(p_ac);
    LEAF_BLK(AC_WAKE, 3);
    c->r[A4] = mov(c, c->r[A13]);
    c->r[A4] = gsp_add(c, c->r[A4], 0x100, 0);                      // PDATA
    call_original(c, ANIMATE_BACK, AC_R_ANIM);
    return false;
r_anim:
    LEAF_BLK(AC_R_ANIM, 1);
    if (c->n) {
        hit(p_ac_end);
        LEAF_BLK(AC_EXIT, 2);                                       // EXIT_ANIM_CROWD: RETP
        const uint32_t t = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
        c->r[A7] = ANIBOBJ_B;                                       // exgpc a7: the address after it
        c->pc = t;
        return false;
    }
    LEAF_BLK(0xFF9B1750u, 1);
    if (!c->z) goto loop;
    hit(p_ac_frame);
    LEAF_BLK(0xFF9B1760u, 3);
    c->r[A0] = mov_ld(c, c->r[A4] + 0x30, 1);                       // FRAME
    c->r[A10] = mov(c, c->r[A0]);
    if (!call_leaf(c, AC_R_OBJ, anibobj_b)) return false;
    LEAF_BLK(AC_R_OBJ, 1);
    goto loop;
}
template <uint32_t A>
bool ac_entry(gsp_t *c, Blocks &blk)
{
    return anim_crowd_at(c, blk, A);
}

// ---- the arena's camera flashes: SET_GAME_FLASHES2 (a process: a8 times, every 2 ticks, maybe - always when a9 is
// 1000 - a RANDOM_GAME_FLASHES process), RANDOM_GAME_FLASHES (a flash object at a random spot of the view, a
// camera sound now and then out of a match, its animation through setup_back_anim / ANIM_CROWD, then gone).
// Every call returns to a native continuation (the callees are native at the dispatcher).
namespace fl {
constexpr uint32_t SGF2 = 0xFF9B0670u, ALWAYS = 0xFF9B06F0u, NO_CREATE = 0xFF9B0760u, SGF_WAKE = 0xFF9B07B0u,
                   SGF_END = 0xFF9B07C0u, RGF = 0xFF9B0830u, R_RND1 = 0xFF9B08D0u, R_RND2 = 0xFF9B0930u,
                   RANDOM_2 = 0xFF9B0B40u, R_BEGIN = 0xFF9B0C70u, R_PER = 0xFF9B0D20u, R_RND3 = 0xFF9B0D80u,
                   NO_SOUNDS = 0xFF9B0DE0u, R_SETUP = 0xFF9B0EB0u, AFTER_AC = 0xFF9B0F20u, DONT_BOTHER = 0xFF9B0F50u,
                   SETUP = 0xFF9B1210u, R_ANIMB = 0xFF9B12C0u, FLASH_TYPE_1 = 0xFF9B0F80u, FLASH_TYPE_2 = 0xFF9B10E0u,
                   FLASH1 = 0xFFCD07B0u, RF = 0xFF9B0A90u, RF_R1 = 0xFF9B0AE0u;
constexpr uint32_t GETPRC_A = 0xFF818B80u, PRCSLP_A2 = 0xFF818480u, RNDRNG0_A = 0xFF80FD40u, RNDPER_A = 0xFF80FE30u,
                   BEGINOBJW_A = 0xFF804450u, TRIPLE_SOUND_A = 0xFF8ACE40u, HCOUNT_A = 0xC00001C0u,
                   WORLDTLY_A = 0x01000150u, WORLDTLX_INT = 0x01000140u, GAMSTATE_A = 0x010F27E0u;
Probe p_sgf("SET_GAME_FLASHES2: a tick"), p_sgf_new("SET_GAME_FLASHES2: a flash"), p_rgf("RANDOM_GAME_FLASHES"),
    p_rgf_shift("RANDOM_GAME_FLASHES: shifted off the middle"), p_rgf_sound("RANDOM_GAME_FLASHES: a sound"),
    p_rgf_none("RANDOM_GAME_FLASHES: off the top: none"), p_rf("RANDOM_FLASHES");
}  // namespace fl

bool flash_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fl;
    switch (at) {
    case SGF2: goto sgf2;
    case NO_CREATE: goto no_create;
    case SGF_WAKE: goto sgf_wake;
    case SGF_END: goto sgf_end;
    case RGF: goto rgf;
    case RF: goto rf;
    case RF_R1: goto rf_r1;
    case RANDOM_2: goto random_2;
    case R_RND1: goto r_rnd1;
    case R_RND2: goto r_rnd2;
    case R_BEGIN: goto r_begin;
    case R_PER: goto r_per;
    case R_RND3: goto r_rnd3;
    case NO_SOUNDS: goto no_sounds;
    case R_SETUP: goto r_setup;
    case SETUP: goto setup;
    case R_ANIMB: goto r_animb;
    default: return false;
    }
sgf2:
    hit(p_sgf);
    LEAF_BLK(SGF2, 2);                                              // SET_GAME_FLASHES2
    gsp_sub(c, c->r[A9], 1000, 0);
    if (!c->z) {
        LEAF_BLK(0xFF9B06A0u, 3);
        c->r[A0] = in_word(c, kInHcount, HCOUNT_A);
        c->r[A0] = gsp_srl(c, c->r[A0], 1);
        if (!c->c) goto no_create;
    }
    hit(p_sgf_new);
    LEAF_BLK(ALWAYS, 3);                                            // ALWAYS_FLASH: CREATE0 RANDOM_GAME_FLASHES
    c->r[A1] = 0;
    c->z = 1;
    c->r[A7] = mov(c, RGF);
    call_original(c, GETPRC_A, NO_CREATE);
    return false;
no_create:
    LEAF_BLK(NO_CREATE, 2);                                         // NO_CREATE_RANDOM_G: SLEEP 2
    c->r[A0] = mov(c, 2);
    call_original(c, PRCSLP_A2, SGF_WAKE);
    return false;
sgf_wake:
    LEAF_BLK(SGF_WAKE, 1);
    if (--c->r[A8] != 0) goto sgf2;                                 // dsjs a8
sgf_end:
    LEAF_BLK(SGF_END, 3);                                           // NO_CREATE_ANY_FLASH
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, 0x011B4670u, 0, c->r[A0]);                            // FLASH_FLAG
    c->pc = 0xFF8185E0u;                                            // jauc SUCIDE
    return false;

rgf:
    hit(p_rgf);
    LEAF_BLK(RGF, 5);                                               // RANDOM_GAME_FLASHES
    c->r[A0] = mov_ld(c, WORLDTLY_A, 1);
    c->r[A0] = gsp_sra(c, c->r[A0], 16);
    c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
    c->r[A0] = gsp_add(c, c->r[A0], 30, 0);
    call_original(c, RNDRNG0_A, R_RND1);
    return false;
r_rnd1:
    LEAF_BLK(R_RND1, 3);
    push_l(c, c->r[A0]);
    c->r[A0] = mov(c, 400);
    call_original(c, RNDRNG0_A, R_RND2);
    return false;
r_rnd2:
    LEAF_BLK(R_RND2, 4);
    c->r[A1] = mov_ld(c, WORLDTLX_INT, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    gsp_sub(c, c->r[A1], 0x3E8, 0);
    if (!is_lt(c)) {
        LEAF_BLK(0xFF9B09A0u, 2);
        gsp_sub(c, c->r[A1], 0x440, 0);
        if (!is_gt(c)) {
            hit(p_rgf_shift);
            LEAF_BLK(0xFF9B09D0u, 4);
            c->r[A1] = mov(c, 0x58);
            c->r[A2] = in_word(c, kInHcount, HCOUNT_A);
            c->r[A2] |= 2;
            c->z = c->r[A2] == 0;
            if (!c->z) {
                LEAF_BLK(0xFF9B0A60u, 1);
                c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);
            }
            LEAF_BLK(0xFF9B0A70u, 2);                               // NOW_SHIFT_FLASH
            c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
        }
    }
    goto random_2;

rf:
    hit(p_rf);
    LEAF_BLK(RF, 2);                                                // RANDOM_FLASHES
    c->r[A0] = mov(c, 200);
    call_original(c, RNDRNG0_A, RF_R1);
    return false;
rf_r1:
    LEAF_BLK(RF_R1, 3);
    push_l(c, c->r[A0]);
    c->r[A0] = mov(c, 400);
    call_original(c, RNDRNG0_A, RANDOM_2);
    return false;

random_2:
    LEAF_BLK(RANDOM_2, 3);                                          // RANDOM_2
    c->r[A1] = pop_l(c);
    c->r[A1] = mov(c, c->r[A1]);
    if (c->n) {
        hit(p_rgf_none);
        continue_original(c, DONT_BOTHER);
        return false;
    }
    LEAF_BLK(0xFF9B0B70u, 9);
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A1] = gsp_sll(c, c->r[A1], 16);
    c->r[A2] = mov(c, FLASH1);
    c->r[A3] = mov(c, 89);
    c->r[A4] = mov(c, 0x8002);                                      // DMAWNZ
    c->r[A5] = 0;
    c->z = 1;
    c->r[A6] = 0;
    c->r[A7] = 0;
    call_original(c, BEGINOBJW_A, R_BEGIN);
    return false;
r_begin:
    LEAF_BLK(R_BEGIN, 3);
    c->r[A0] = mov_ld(c, GAMSTATE_A, 0);
    gsp_sub(c, c->r[A0], 4, 0);                                     // INGAME
    if (c->z) goto no_sounds;
    LEAF_BLK(0xFF9B0CD0u, 2);
    c->r[A0] = mov(c, 500);
    call_original(c, RNDPER_A, R_PER);
    return false;
r_per:
    LEAF_BLK(R_PER, 1);
    if (c->c || c->z) goto no_sounds;
    hit(p_rgf_sound);
    LEAF_BLK(0xFF9B0D30u, 2);
    c->r[A0] = mov(c, 2);
    call_original(c, RNDRNG0_A, R_RND3);
    return false;
r_rnd3:
    LEAF_BLK(R_RND3, 3);
    c->r[A0] = gsp_add(c, c->r[A0], 0x4A, 0);
    c->r[A3] = mov(c, c->r[A0]);
    call_original(c, TRIPLE_SOUND_A, NO_SOUNDS);
    return false;
no_sounds:
    LEAF_BLK(NO_SOUNDS, 4);                                         // NO_SOUNDS
    c->r[A1] = mov(c, FLASH_TYPE_1);
    c->r[A0] = in_word(c, kInHcount, HCOUNT_A);
    c->z = !(c->r[A0] & 1);
    if (!c->z) {
        LEAF_BLK(0xFF9B0E60u, 1);
        c->r[A1] = mov(c, FLASH_TYPE_2);
    }
    LEAF_BLK(0xFF9B0E90u, 1);
    gsp_push(c, R_SETUP);                                           // callr setup_back_anim
setup:
    LEAF_BLK(SETUP, 6);
    c->r[A4] = mov(c, c->r[A13]);
    c->r[A4] = gsp_add(c, c->r[A4], 0x100, 0);                      // PDATA
    gsp_st(c, c->r[A4], 1, c->r[A1]);                               // SCPTR
    c->r[A1] = 1;                                                   // movk
    gsp_st(c, c->r[A4] + 0x20, 0, c->r[A1]);                        // TIME
    call_original(c, ANIMATE_BACK, R_ANIMB);
    return false;
r_animb:
    LEAF_BLK(R_ANIMB, 2);
    c->r[A0] = mov_ld(c, c->r[A4] + 0x30, 1);                       // FRAME
    if (!anibobj_b(c, blk)) return false;                           // jruc ANIBOBJ_B (its RETS returns to R_SETUP)
    if (c->pc != R_SETUP) return false;
r_setup:
    LEAF_BLK(R_SETUP, 4);                                           // JSRP ANIM_CROWD
    c->r[A7] = R_SETUP + 0x10;                                      // getpc
    c->r[A7] = gsp_add(c, c->r[A7], 0x60, 0);
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A7]);
    return anim_crowd_at(c, blk, AC);
}
template <uint32_t A>
bool flash_entry(gsp_t *c, Blocks &blk)
{
    return flash_at(c, blk, A);
}

// RANDOM_GAME_FLASHES after its ANIM_CROWD: the flash object deleted (DELOBJA8), then DIE.
constexpr uint32_t RGF_DEL = 0xFF9B0F20u, RGF_DIE = 0xFF9B0F50u;
bool rgf_del(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RGF_DEL, 1);
    call_original(c, 0xFF803650u, RGF_DIE);                         // calla DELOBJA8
    return false;
}
bool rgf_die(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(RGF_DIE, 1);
    c->pc = 0xFF8185E0u;                                            // jauc SUCIDE
    return false;
}

// DUMRETS (dma_it_out's #nxt): just RETS - WHICH_SCREEN's routine on the match screen (DISPLAY calls it every frame).
bool dumrets(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(DIO_NXT, 1);
    leaf_rets(c);
    return true;
}

template <uint32_t A>
bool dio_entry(gsp_t *c, Blocks &blk)
{
    return dma_it_out_at(c, blk, A);
}
template <uint32_t A>
bool blast_entry(gsp_t *c, Blocks &blk)
{
    return blast_at(c, blk, A);
}

}  // namespace

namespace {

// PROGRESS.ASM, the wrestlers on the "get ready" screens (__blk462): each tick (SLOOP 1) move (wrestler_veladd) and
// animate (animate_wrestler) - #loop1; #loop2 animates only; #loop first sets the x speed (TEMP_SPEED, doubled while
// a button is held: get_all_buttons_cur2). The callees are native at the dispatcher; their returns are entries here.
namespace pw {
constexpr uint32_t L1 = 0xFF9BBC40u, L1_R1 = 0xFF9BBC70u, L1_R2 = 0xFF9BBCA0u, L2 = 0xFF9BC390u, L2_R = 0xFF9BC3C0u,
                   L = 0xFF9BC650u, L_R = 0xFF9BC6B0u, L_NB = 0xFF9BC6D0u, L_R1 = 0xFF9BC720u, L_R2 = 0xFF9BC750u,
                   VELADD = 0xFF83BF00u, ANIMATE = 0xFF846EE0u, GABC2 = 0xFF814420u, PRCLSP = 0xFF818490u,
                   TEMP_SPEED = 0x011B43A0u;
}
Probe p_pw("get ready screen: a wrestler tick");
bool pw_sloop(gsp_t *c, Blocks &blk, uint32_t at, uint32_t loop)
{
    LEAF_BLK(at, 3);
    c->r[A0] = 1;                                                   // movk: SLOOP 1
    c->r[A7] = mov(c, loop);
    c->pc = pw::PRCLSP;
    return false;
}
bool pregame_walk_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pw;
    switch (at) {
    case L1:
        hit(p_pw);
        LEAF_BLK(L1, 1);
        call_original(c, VELADD, L1_R1);
        return false;
    case L1_R1:
        LEAF_BLK(L1_R1, 1);
        call_original(c, ANIMATE, L1_R2);
        return false;
    case L1_R2: return pw_sloop(c, blk, L1_R2, L1);
    case L2:
        hit(p_pw);
        LEAF_BLK(L2, 1);
        call_original(c, ANIMATE, L2_R);
        return false;
    case L2_R: return pw_sloop(c, blk, L2_R, L2);
    case L:
        hit(p_pw);
        LEAF_BLK(L, 2);
        c->r[A3] = mov_ld(c, TEMP_SPEED, 1);
        call_original(c, GABC2, L_R);
        return false;
    case L_R:
        LEAF_BLK(L_R, 1);
        if (!c->z) {
            LEAF_BLK(0xFF9BC6C0u, 1);
            c->r[A3] = gsp_sll(c, c->r[A3], 1);
        }
        [[fallthrough]];
    case L_NB:
        LEAF_BLK(L_NB, 2);
        gsp_st(c, c->r[A13] + 0x2D0, 1, c->r[A3]);                  // OBJ_XVEL
        call_original(c, VELADD, L_R1);
        return false;
    case L_R1:
        LEAF_BLK(L_R1, 1);
        call_original(c, ANIMATE, L_R2);
        return false;
    case L_R2: return pw_sloop(c, blk, L_R2, L);
    default: return false;
    }
}
template <uint32_t A>
bool pregame_walk_entry(gsp_t *c, Blocks &blk) { return pregame_walk_at(c, blk, A); }

// PROGRESS.ASM __blk423 #sel_box_wait (the question box: a9 = the choice, a10 = the one shown, a11 = ticks): a new
// choice: a sound and hilight (the original's, returning to #no_change); each tick a button ends it (#sel_done: the
// original), the stick up / down picks, a11 running out ends it.
namespace sb {
constexpr uint32_t WAIT = 0xFF9B6BD0u, CHANGED = 0xFF9B6BF0u, NO_CHANGE = 0xFF9B6C70u, WAKE = 0xFF9B6CB0u,
                   R_BUT = 0xFF9B6CE0u, R_STICK = 0xFF9B6D20u, SEL_DONE = 0xFF9B6E10u, GABC = 0xFF8142E0u,
                   GASC = 0xFF813EC0u;
}
Probe p_sb2("get ready: question box: a tick");
bool sel_box_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace sb;
    switch (at) {
    case WAIT: break;
    case NO_CHANGE: goto no_change;
    case WAKE: goto wake;
    case R_BUT: goto r_but;
    case R_STICK: goto r_stick;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(WAIT, 2);
        gsp_sub(c, c->r[A10], c->r[A9], 0);
        if (!c->z) {
            continue_original(c, CHANGED);
            return false;
        }
    no_change:
        LEAF_BLK(NO_CHANGE, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, 0xFF818480u, WAKE);
        return false;
    wake:
        hit(p_sb2);
        LEAF_BLK(WAKE, 1);
        call_original(c, GABC, R_BUT);
        return false;
    r_but:
        LEAF_BLK(R_BUT, 1);
        if (!c->z) {
            continue_original(c, SEL_DONE);
            return false;
        }
        LEAF_BLK(0xFF9B6CF0u, 1);
        call_original(c, GASC, R_STICK);
        return false;
    r_stick:
        LEAF_BLK(R_STICK, 1);
        if (c->z) {
            LEAF_BLK(0xFF9B6D30u, 1);
            if (--c->r[A11] != 0) continue;                         // dsj a11,#sel_box_wait
            LEAF_BLK(0xFF9B6D40u, 1);
            continue_original(c, SEL_DONE);
            return false;
        }
        LEAF_BLK(0xFF9B6D50u, 2);                                   // #do_stick
        c->z = !(c->r[A0] & 1);
        if (!c->z) {
            LEAF_BLK(0xFF9B6D70u, 2);
            c->r[A9] &= ~1u;
            c->z = c->r[A9] == 0;
            continue;
        }
        LEAF_BLK(0xFF9B6DB0u, 2);                                   // #no_sel_up
        c->z = !((c->r[A0] >> 1) & 1);
        if (c->z) continue;
        LEAF_BLK(0xFF9B6DD0u, 2);
        c->r[A9] |= 1;
        c->z = c->r[A9] == 0;
    }
}
template <uint32_t A>
bool sel_box_entry(gsp_t *c, Blocks &blk) { return sel_box_at(c, blk, A); }

// PROGRESS.ASM __blk423 #move_on_loop (the question box screen comes down): WORLDTLY += 18h a tick (BGND_UD1,
// SLEEPK 1) until 252; then 255, BGND_UD1, SLEEPK 1; then the question: ind_select (JSRP, the original) or the box
// wait (#norm, 4 seconds).
namespace mo {
constexpr uint32_t LOOP = 0xFF9B68D0u, R_BG = 0xFF9B69D0u, WAKE = 0xFF9B6A10u, DONE = 0xFF9B6A20u,
                   D_R_BG = 0xFF9B6AB0u, D_WAKE = 0xFF9B6AF0u, IND_SELECT = 0xFF9B7B40u, WORLDTLY = 0x01000150u,
                   BGND_UD1 = 0xFF819F80u, PRCSLP = 0xFF818480u, QUESTION_TYPE = 0x011B4680u;
}
Probe p_mo("get ready: the question box comes down: a tick"), p_mo_ind("get ready: the question box: ind_select");
bool move_on_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace mo;
    switch (at) {
    case LOOP: break;
    case R_BG: goto r_bg;
    case WAKE: goto wake;
    case DONE: goto done;
    case D_R_BG: goto d_r_bg;
    case D_WAKE: goto d_wake;
    default: return false;
    }
    for (;;) {
        hit(p_mo);
        LEAF_BLK(LOOP, 5);
        c->r[A0] = mov_ld(c, WORLDTLY, 1);
        c->r[A0] = gsp_add(c, c->r[A0], 0x00180000u, 0);
        gsp_st(c, WORLDTLY, 1, c->r[A0]);
        gsp_sub(c, c->r[A0], 0x00FC0000u, 0);                       // cmpi [252,0]
        if (!(c->n ^ c->v)) break;                                  // jrge #move_done
        LEAF_BLK(0xFF9B69A0u, 1);
        call_original(c, BGND_UD1, R_BG);
        return false;
    r_bg:
        LEAF_BLK(R_BG, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 1);                                          // jruc #move_on_loop
    }
done:
    LEAF_BLK(DONE, 3);
    c->r[A0] = mov(c, 0x00FF0000u);
    gsp_st(c, WORLDTLY, 1, c->r[A0]);
    call_original(c, BGND_UD1, D_R_BG);
    return false;
d_r_bg:
    LEAF_BLK(D_R_BG, 2);
    c->r[A0] = 1;                                                   // SLEEPK 1
    call_original(c, PRCSLP, D_WAKE);
    return false;
d_wake:
    LEAF_BLK(D_WAKE, 2);
    c->r[A14] = mov_ld(c, QUESTION_TYPE, 0);
    if (!c->z) {
        hit(p_mo_ind);
        LEAF_BLK(0xFF9B6B30u, 4);                                   // JSRP ind_select
        c->r[A7] = gsp_add(c, 0xFF9B6B40u, 0x60, 0);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->pc = IND_SELECT;
        return false;
    }
    LEAF_BLK(0xFF9B6BB0u, 1);                                       // #norm
    c->r[A11] = mov(c, 0xD4);                                       // TSEC*4
    return sel_box_at(c, blk, sb::WAIT);
}
template <uint32_t A>
bool move_on_entry(gsp_t *c, Blocks &blk) { return move_on_at(c, blk, A); }

// __blk423 flash_it (JSRP; a9 = the player: 0 or not): his sel_objects picture (8th / 10th) lit (OCONST 1f1fh) and
// flashed 3 times: OCTRL bit 3 on and bit 1 off, 3 ticks, back, 3 ticks. a9 kept (PUSHP).
namespace fi {
constexpr uint32_t TOP = 0xFF9B4CC0u, LOOP = 0xFF9B4DD0u, MID = 0xFF9B4EB0u, END = 0xFF9B4F90u;
}
Probe p_fi("flash_it: a flash");
bool flash_it_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fi;
    switch (at) {
    case TOP: break;
    case LOOP: goto loop;
    case MID: goto mid;
    case END: goto end;
    default: return false;
    }
    LEAF_BLK(TOP, 3);
    c->r[A10] = mov(c, 0x011B77D0u);                                // sel_objects
    c->r[A9] = mov(c, c->r[A9]);
    if (!c->z) {
        LEAF_BLK(0xFF9B4D10u, 2);
        c->r[A10] = gsp_add(c, c->r[A10], 0x140, 0);
    } else {
        LEAF_BLK(0xFF9B4D40u, 1);                                   // #flash_p1
        c->r[A10] = gsp_add(c, c->r[A10], 0x100, 0);
    }
    LEAF_BLK(0xFF9B4D60u, 5);                                       // #do_flash_it
    c->r[A12] -= c->fs[1];                                          // PUSHP a9
    gsp_st(c, c->r[A12], 1, c->r[A9]);
    c->r[A8] = mov_ld(c, c->r[A10], 1);
    c->r[A9] = mov(c, 0x1F1F);
    gsp_st(c, c->r[A8] + 0x160, 0, c->r[A9]);                       // OCONST
    c->r[A11] = 3;                                                  // movk
    for (;;) {
    loop:
        hit(p_fi);
        LEAF_BLK(LOOP, 6);
        c->r[A9] = mov_ld(c, c->r[A8] + 0xF0, 0);                   // OCTRL
        c->r[A9] |= 8;
        c->r[A9] &= ~2u;
        c->z = c->r[A9] == 0;
        gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A9]);
        c->r[A0] = 3;                                               // SLEEPK 3
        call_original(c, 0xFF818480u, MID);
        return false;
    mid:
        LEAF_BLK(MID, 6);
        c->r[A9] = mov_ld(c, c->r[A8] + 0xF0, 0);
        c->r[A9] &= ~8u;
        c->r[A9] |= 2;
        c->z = c->r[A9] == 0;
        gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A9]);
        c->r[A0] = 3;
        call_original(c, 0xFF818480u, END);
        return false;
    end:
        LEAF_BLK(END, 1);
        if (--c->r[A11] == 0) break;                                // dsjs a11
    }
    LEAF_BLK(0xFF9B4FA0u, 3);
    c->r[A9] = mov_ld(c, c->r[A12], 1);                             // PULLP a9
    c->r[A12] += c->fs[1];
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);                // RETP
        c->r[A12] += 32;
        c->r[A7] = 0xFF9B4FE0u;                                     // exgpc a7
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool flash_it_entry(gsp_t *c, Blocks &blk) { return flash_it_at(c, blk, A); }

// PROGRESS.ASM hilight (a9 = the choice: 0 or not): the 8 sel_objects' bit 2 of OCTRL on or off (each object its
// own way round), then 4 more objects' palettes (pal_getf). a0, a9-a11 kept.
struct HiBit {
    uint32_t ori, andni, set;
    bool andni_if_zero;                     // jrz: off when a9 == 0; jrnz: off when a9 != 0
};
constexpr HiBit HI_BITS[8] = {
    {0xFF9B4220u, 0xFF9B4260u, 0xFF9B4290u, false}, {0xFF9B4300u, 0xFF9B4340u, 0xFF9B4370u, false},
    {0xFF9B43E0u, 0xFF9B4420u, 0xFF9B4450u, true},  {0xFF9B44C0u, 0xFF9B4500u, 0xFF9B4530u, true},
    {0xFF9B45A0u, 0xFF9B45E0u, 0xFF9B4610u, true},  {0xFF9B4680u, 0xFF9B46C0u, 0xFF9B46F0u, true},
    {0xFF9B4760u, 0xFF9B47A0u, 0xFF9B47D0u, false}, {0xFF9B4840u, 0xFF9B4880u, 0xFF9B48B0u, false}};
struct HiPal {
    uint32_t on, off, call, ret;
    bool on_if_zero;
    uint32_t on_pal, off_pal;
};
constexpr HiPal HI_PALS[4] = {
    {0xFF9B4930u, 0xFF9B48F0u, 0xFF9B4960u, 0xFF9B4990u, true, 0xFFD1F3D0u, 0xFFD18E30u},
    {0xFF9B4A20u, 0xFF9B49E0u, 0xFF9B4A50u, 0xFF9B4A80u, true, 0xFFD0C4B0u, 0xFFD0C470u},
    {0xFF9B4B10u, 0xFF9B4AD0u, 0xFF9B4B40u, 0xFF9B4B70u, false, 0xFFD1F3D0u, 0xFFD18E30u},
    {0xFF9B4C00u, 0xFF9B4BC0u, 0xFF9B4C30u, 0xFF9B4C60u, false, 0xFFD0C4B0u, 0xFFD0C470u}};
constexpr uint32_t HILIGHT = 0xFF9B4180u;
bool hilight(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(HILIGHT, 6);
    push_regs(c, {A0, A9, A10, A11});
    c->r[A10] = mov(c, 0x011B77D0u);                                // sel_objects
    c->r[A11] = mov_ld(c, c->r[A10], 1);
    c->r[A10] += c->fs[1];
    c->r[A14] = mov_ld(c, c->r[A11] + 0xF0, 0);                     // OCTRL
    c->r[A9] = mov(c, c->r[A9]);
    for (int k = 0; k < 8; k++) {
        const HiBit &b = HI_BITS[k];
        const bool zero = c->z;
        if (zero == b.andni_if_zero) {
            LEAF_BLK(b.andni, 1);
            c->r[A14] &= ~2u;
        } else {
            LEAF_BLK(b.ori, 2);
            c->r[A14] |= 2;
        }
        c->z = c->r[A14] == 0;
        LEAF_BLK(b.set, k < 7 ? 5 : 3);
        gsp_st(c, c->r[A11] + 0xF0, 0, c->r[A14]);
        if (k < 7) {
            c->r[A11] = mov_ld(c, c->r[A10], 1);
            c->r[A10] += c->fs[1];
            c->r[A14] = mov_ld(c, c->r[A11] + 0xF0, 0);
        }
        c->r[A9] = mov(c, c->r[A9]);
    }
    for (int k = 0; k < 4; k++) {
        const HiPal &p = HI_PALS[k];
        if (c->z == p.on_if_zero) {
            LEAF_BLK(p.on, 1);
            c->r[A0] = mov(c, p.on_pal);
        } else {
            LEAF_BLK(p.off, 2);
            c->r[A0] = mov(c, p.off_pal);
        }
        LEAF_BLK(p.call, 1);
        if (!call_leaf(c, p.ret, pal_getf_leaf)) return false;
        LEAF_BLK(p.ret, 4);
        c->r[A11] = mov_ld(c, c->r[A10], 1);
        c->r[A10] += c->fs[1];
        gsp_st(c, c->r[A11] + 0x150, 0, c->r[A0]);                  // OPAL
        if (k < 3) c->r[A9] = mov(c, c->r[A9]);
    }
    pop_regs(c, {A11, A10, A9, A0});
    leaf_rets(c);
    return true;
}

// set_pcurs_pos: each player's cursor pair (pcurs_obj) to the row of his choice (a9 bit 0 / 1), with a sound when
// it moves.
constexpr uint32_t SET_PCURS_POS = 0xFF9B87E0u;
bool set_pcurs_pos(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SET_PCURS_POS, 5);
    c->r[A8] = mov(c, 0x011B4810u);                                 // pcurs_obj
    c->r[A0] = mov_ld(c, c->r[A8], 1);
    c->r[A8] += c->fs[1];
    c->r[A1] = mov(c, 0x15D);
    c->z = !(c->r[A9] & 1);
    if (!c->z) {
        LEAF_BLK(0xFF9B8860u, 1);
        c->r[A1] = mov(c, 0x1B8);
    }
    static const uint32_t cmp_blk[2] = {0xFF9B8880u, 0xFF9B8A20u}, snd_blk[2] = {0xFF9B88C0u, 0xFF9B8A70u},
                          snd_r[2] = {0xFF9B8930u, 0xFF9B8AE0u}, set_blk[2] = {0xFF9B8950u, 0xFF9B8B00u};
    for (int p = 0; p < 2; p++) {
        if (p == 1) {
            LEAF_BLK(cmp_blk[1], 4);
            c->r[A0] = mov_ld(c, c->r[A8], 1);
            c->r[A8] += c->fs[1];
        } else {
            LEAF_BLK(cmp_blk[0], 3);
        }
        c->r[A2] = mov_ld(c, c->r[A0] + 0xB0, 0);                   // OYPOS
        gsp_sub(c, c->r[A2], c->r[A1], 0);
        if (!c->z) {
            LEAF_BLK(snd_blk[p], 4);
            push_l(c, c->r[A0]);
            push_l(c, c->r[A1]);
            c->r[A0] = mov(c, 0xC7);
            if (!call_leaf(c, snd_r[p], triple_sound)) return false;
            LEAF_BLK(snd_r[p], 2);
            c->r[A1] = pop_l(c);
            c->r[A0] = pop_l(c);
        }
        LEAF_BLK(set_blk[p], p == 0 ? 7 : 5);
        gsp_st(c, c->r[A0] + 0xB0, 0, c->r[A1]);
        c->r[A0] = mov_ld(c, c->r[A8], 1);
        c->r[A8] += c->fs[1];
        c->r[A1] = gsp_sub(c, c->r[A1], 8, 0);
        gsp_st(c, c->r[A0] + 0xB0, 0, c->r[A1]);
        if (p == 0) {
            c->r[A1] = mov(c, 0x15D);
            c->z = !((c->r[A9] >> 1) & 1);
            if (!c->z) {
                LEAF_BLK(0xFF9B8A00u, 1);
                c->r[A1] = mov(c, 0x1B8);
            }
        }
    }
    leaf_rets(c);
    return true;
}

// __blk462 #sel_wait (the 2 player "which match" question; a9 = the choice bits, p1sel / p2sel = picked): each tick
// the cursors and highlights, SLEEPK 1, each player not yet picked: a button picks (a flash_pcurs process), the stick
// moves his choice; a11 ticks. Both picked or the time out: #both_selected (the original).
namespace qw {
constexpr uint32_t SW = 0xFF9B7BF0u, SET_CURS = 0xFF9B7D30u, R_SPP = 0xFF9B7D50u, DO_HI = 0xFF9B7DC0u,
                   R_HI = 0xFF9B7DE0u, WAKE = 0xFF9B7E30u, R_B1 = 0xFF9B7EB0u, R_GP1 = 0xFF9B7FC0u,
                   R_S1 = 0xFF9B8020u, CK_P2 = 0xFF9B8040u, R_B2 = 0xFF9B80C0u, R_GP2 = 0xFF9B81D0u,
                   R_S2 = 0xFF9B8230u, P2_DONE = 0xFF9B8250u, BOTH = 0xFF9B8410u, P1SEL = 0x011B4890u,
                   P2SEL = 0x011B48A0u, FLASH_PCURS = 0xFF9B84C0u;
}
Probe p_qw("get ready: 2 player question: a tick");
bool question_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace qw;
    switch (at) {
    case SW: break;
    case SET_CURS: goto set_curs;
    case R_SPP: goto r_spp;
    case DO_HI: goto do_hi;
    case R_HI: goto r_hi;
    case WAKE: goto wake;
    case R_B1: goto r_b1;
    case R_GP1: goto r_gp1;
    case R_S1: goto r_s1;
    case CK_P2: goto ck_p2;
    case R_B2: goto r_b2;
    case R_GP2: goto r_gp2;
    case R_S2: goto r_s2;
    case P2_DONE: goto p2_done;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(SW, 5);
        c->r[A0] = mov_ld(c, P1SEL, 0);
        c->r[A1] = mov_ld(c, P2SEL, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 1);
        c->r[A0] |= c->r[A1];
        c->z = c->r[A0] == 0;
        if (!c->z) {
            LEAF_BLK(0xFF9B7C80u, 2);
            gsp_sub(c, c->r[A0], 3, 0);
            if (c->z) goto both;
            LEAF_BLK(0xFF9B7CB0u, 2);
            c->z = !(c->r[A0] & 1);
            if (!c->z) {
                LEAF_BLK(0xFF9B7CD0u, 2);
                c->z = !(c->r[A9] & 1);
                if (c->z) goto both;
            }
            LEAF_BLK(0xFF9B7CF0u, 2);
            c->z = !((c->r[A0] >> 1) & 1);
            if (!c->z) {
                LEAF_BLK(0xFF9B7D10u, 2);
                c->z = !((c->r[A9] >> 1) & 1);
                if (c->z) goto both;
            }
        }
    set_curs:
        hit(p_qw);
        LEAF_BLK(SET_CURS, 1);
        if (!call_leaf(c, R_SPP, set_pcurs_pos)) return false;
    r_spp:
        LEAF_BLK(R_SPP, 3);
        c->r[A10] = mov(c, c->r[A9]);
        gsp_sub(c, c->r[A9], 3, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B7DB0u, 1);                               // #coop
            c->r[A9] = 1;
        } else {
            LEAF_BLK(0xFF9B7D90u, 2);
            c->r[A9] = 0;
            c->z = 1;
        }
    do_hi:
        LEAF_BLK(DO_HI, 1);
        if (!call_leaf(c, R_HI, hilight)) return false;
    r_hi:
        LEAF_BLK(R_HI, 3);
        c->r[A9] = mov(c, c->r[A10]);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, 0xFF818480u, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 2);
        c->r[A0] = mov_ld(c, P1SEL, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B7E70u, 2);
            c->r[A0] = 0;
            c->z = 1;
            if (!call_leaf(c, R_B1, get_but_val_cur)) return false;
        r_b1:
            LEAF_BLK(R_B1, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {
                LEAF_BLK(0xFF9B7ED0u, 1);
                c->r[A0] = 1;
            }
            LEAF_BLK(0xFF9B7EE0u, 8);
            gsp_st(c, P1SEL, 0, c->r[A0]);
            push_l(c, c->r[A10]);
            push_l(c, c->r[A11]);
            c->r[A11] = 0;
            c->z = 1;
            c->r[A10] = mov(c, c->r[A0]);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, FLASH_PCURS);
            if (!call_leaf(c, R_GP1, getprc)) return false;
        r_gp1:
            LEAF_BLK(R_GP1, 4);
            c->r[A11] = pop_l(c);
            c->r[A10] = pop_l(c);
            c->r[A0] = 0;
            c->z = 1;
            if (!call_leaf(c, R_S1, get_stick_val_cur)) return false;
        r_s1:
            LEAF_BLK(R_S1, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {                                            // #dop1_stick
                LEAF_BLK(0xFF9B8280u, 2);
                c->z = !(c->r[A0] & 1);
                if (!c->z) {
                    LEAF_BLK(0xFF9B82A0u, 2);
                    c->r[A9] &= ~1u;
                    c->z = c->r[A9] == 0;
                } else {
                    LEAF_BLK(0xFF9B82E0u, 2);
                    c->z = !((c->r[A0] >> 1) & 1);
                    if (!c->z) {
                        LEAF_BLK(0xFF9B8300u, 2);
                        c->r[A9] |= 1;
                        c->z = c->r[A9] == 0;
                    }
                }
            }
        }
    ck_p2:
        LEAF_BLK(CK_P2, 2);
        c->r[A0] = mov_ld(c, P2SEL, 0);
        if (c->z) {
            LEAF_BLK(0xFF9B8080u, 2);
            c->r[A0] = 1;                                           // movk
            if (!call_leaf(c, R_B2, get_but_val_cur)) return false;
        r_b2:
            LEAF_BLK(R_B2, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {
                LEAF_BLK(0xFF9B80E0u, 1);
                c->r[A0] = 1;
            }
            LEAF_BLK(0xFF9B80F0u, 8);
            gsp_st(c, P2SEL, 0, c->r[A0]);
            push_l(c, c->r[A10]);
            push_l(c, c->r[A11]);
            c->r[A11] = 1;                                          // movk
            c->r[A10] = mov(c, c->r[A0]);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, FLASH_PCURS);
            if (!call_leaf(c, R_GP2, getprc)) return false;
        r_gp2:
            LEAF_BLK(R_GP2, 4);
            c->r[A11] = pop_l(c);
            c->r[A10] = pop_l(c);
            c->r[A0] = 1;                                           // movk
            if (!call_leaf(c, R_S2, get_stick_val_cur)) return false;
        r_s2:
            LEAF_BLK(R_S2, 2);
            c->r[A0] = mov(c, c->r[A0]);
            if (!c->z) {                                            // #dop2_stick: back to #sel_wait
                LEAF_BLK(0xFF9B8340u, 2);
                c->z = !(c->r[A0] & 1);
                if (!c->z) {
                    LEAF_BLK(0xFF9B8360u, 2);
                    c->r[A9] &= ~2u;
                    c->z = c->r[A9] == 0;
                    continue;
                }
                LEAF_BLK(0xFF9B83A0u, 2);
                c->z = !((c->r[A0] >> 1) & 1);
                if (c->z) continue;
                LEAF_BLK(0xFF9B83C0u, 2);
                c->r[A9] |= 2;
                c->z = c->r[A9] == 0;
                continue;
            }
        }
    p2_done:
        LEAF_BLK(P2_DONE, 1);
        if (--c->r[A11] == 0) {
            LEAF_BLK(0xFF9B8270u, 1);                               // jruc #both_selected
            break;
        }
    }
both:
    continue_original(c, BOTH);
    return false;
}
template <uint32_t A>
bool question_entry(gsp_t *c, Blocks &blk) { return question_at(c, blk, A); }

// flash_pcurs (a10 = picked, a11 = the player): not picked (the question loop starts one every tick): SUCIDE;
// picked: a sound, the player's cursor lit white (OCONST 0101h) and flashed 3 times (OCTRL bit 3 on and bit 1 off,
// 3 ticks, back, 3 ticks), SUCIDE.
namespace fpc {
constexpr uint32_t TOP = 0xFF9B84C0u, R_SND = 0xFF9B85A0u, LOOP = 0xFF9B8600u, MID = 0xFF9B86E0u, END = 0xFF9B87A0u;
}
Probe p_fp_none("flash_pcurs: nothing picked"), p_fp_flash("flash_pcurs: a flash");
bool flash_pcurs_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fpc;
    switch (at) {
    case TOP: break;
    case R_SND: goto r_snd;
    case LOOP: goto loop;
    case MID: goto mid;
    case END: goto end;
    default: return false;
    }
    LEAF_BLK(TOP, 2);
    c->r[A10] = mov(c, c->r[A10]);
    if (c->z) {
        hit(p_fp_none);
        LEAF_BLK(0xFF9B87B0u, 1);                                   // #fp_exit
        c->pc = 0xFF8185E0u;                                        // SUCIDE
        return false;
    }
    LEAF_BLK(0xFF9B84E0u, 3);
    c->r[A10] = mov(c, 0x011B4810u);                                // pcurs_obj
    c->r[A11] = mov(c, c->r[A11]);
    if (!c->z) {
        LEAF_BLK(0xFF9B8530u, 1);
        c->r[A10] = gsp_add(c, c->r[A10], 64, 0);
    }
    LEAF_BLK(0xFF9B8550u, 2);                                       // #not_p2
    c->r[A0] = mov(c, 0xCB);
    if (!call_leaf(c, R_SND, triple_sound)) return false;
r_snd:
    LEAF_BLK(R_SND, 4);
    c->r[A9] = mov_ld(c, c->r[A10], 1);
    c->r[A14] = mov(c, 0x0101);
    gsp_st(c, c->r[A9] + 0x160, 0, c->r[A14]);                      // OCONST
    c->r[A11] = 3;                                                  // movk
    for (;;) {
    loop:
        hit(p_fp_flash);
        LEAF_BLK(LOOP, 6);                                          // #fp_loop
        c->r[A8] = mov_ld(c, c->r[A9] + 0xF0, 0);                   // OCTRL
        c->r[A8] |= 8;
        c->r[A8] &= ~2u;
        c->z = c->r[A8] == 0;
        gsp_st(c, c->r[A9] + 0xF0, 0, c->r[A8]);
        c->r[A0] = 3;                                               // SLEEPK 3
        call_original(c, 0xFF818480u, MID);
        return false;
    mid:
        LEAF_BLK(MID, 5);
        c->r[A8] &= ~8u;
        c->r[A8] |= 2;
        c->z = c->r[A8] == 0;
        gsp_st(c, c->r[A9] + 0xF0, 0, c->r[A8]);
        c->r[A0] = 3;
        call_original(c, 0xFF818480u, END);
        return false;
    end:
        LEAF_BLK(END, 1);
        if (--c->r[A11] == 0) break;                                // dsjs a11
    }
    LEAF_BLK(0xFF9B87B0u, 1);                                       // #fp_exit
    c->pc = 0xFF8185E0u;                                            // SUCIDE
    return false;
}
template <uint32_t A>
bool flash_pcurs_entry(gsp_t *c, Blocks &blk) { return flash_pcurs_at(c, blk, A); }
bool flash_pcurs(gsp_t *c, Blocks &blk) { return flash_pcurs_at(c, blk, fpc::TOP); }

// palette_cycle (a8 = a table of palettes, 0-ended; a9 = two objects): every 4 ticks the next palette onto both;
// at the end, from the start again.
namespace pcy {
constexpr uint32_t START = 0xFF9B5470u, LOOP = 0xFF9B5490u, CALL = 0xFF9B54B0u, R_PAL = 0xFF9B54E0u,
                   WAKE = 0xFF9B5590u;
}
Probe p_pcy("palette_cycle: a step");
bool palette_cycle_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pcy;
    switch (at) {
    case START: break;
    case LOOP: goto loop;
    case R_PAL: goto r_pal;
    case WAKE: goto wake;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(START, 2);
        c->r[A10] = mov(c, c->r[A8]);
        c->r[A11] = mov(c, c->r[A9]);
        for (;;) {
        loop:
            LEAF_BLK(LOOP, 2);
            c->r[A0] = mov_ld(c, c->r[A10], 1);
            c->r[A10] += c->fs[1];
            if (c->z) break;
            hit(p_pcy);
            LEAF_BLK(CALL, 1);
            if (!call_leaf(c, R_PAL, pal_getf_leaf)) return false;
        r_pal:
            LEAF_BLK(R_PAL, 6);
            c->r[A14] = mov_ld(c, c->r[A11], 1);
            gsp_st(c, c->r[A14] + 0x150, 0, c->r[A0]);              // OPAL
            c->r[A14] = mov_ld(c, c->r[A11] + 0x20, 1);
            gsp_st(c, c->r[A14] + 0x150, 0, c->r[A0]);
            c->r[A0] = 4;                                           // SLEEPK 4
            call_original(c, 0xFF818480u, WAKE);
            return false;
        wake:
            LEAF_BLK(WAKE, 1);                                      // jruc #pc_loop
        }
    }
}
template <uint32_t A>
bool palette_cycle_entry(gsp_t *c, Blocks &blk) { return palette_cycle_at(c, blk, A); }

// The progress screen (ladder) scrolling: MOVE_PROGRESS (a8 ticks: background, the wrestlers' images, a button ends
// it, SET_SCROLL_SPEED, SLEEPK 1), then STILL_PROGRESS (a8 = 90 ticks: images, a button ends it, at 80 the taunts).
// The callees are native at the dispatcher; their returns are entries. The exits: the original.
namespace mp {
constexpr uint32_t MP = 0xFF9BA180u, R_BG = 0xFF9BA1B0u, R_SIF = 0xFF9BA1F0u, R_GAB = 0xFF9BA240u, R_SSS = 0xFF9BA270u,
                   WAKE = 0xFF9BA2B0u, MP_END = 0xFF9BA2D0u, STILL = 0xFF9BA4B0u, SP_WAKE = 0xFF9BA4F0u,
                   SP_R_SIF = 0xFF9BA520u, SP_R_GAB = 0xFF9BA560u, TAUNTS = 0xFF9BA5A0u, NST = 0xFF9BA640u,
                   EXIT = 0xFF9BA660u, SIF = 0xFF9B00B0u, SIF_R = 0xFF9B00E0u, SSS = 0xFF9BB020u, SSS_R = 0xFF9BB220u,
                   BGND_UD1 = 0xFF819F80u, SET_IMAGES = 0xFF856420u, GABC2 = 0xFF814420u, PRCSLP = 0xFF818480u;
}
Probe p_mp("progress screen: scrolling tick"), p_sp("progress screen: still tick");
// SET_IMAGE_AND_FLASH: set_images (native at the dispatcher), then one time in 4 (HCOUNT) a RANDOM_FLASHES process.
bool sif_at(gsp_t *c, Blocks &blk, bool after)
{
    if (!after) {
        LEAF_BLK(mp::SIF, 1);
        call_original(c, mp::SET_IMAGES, mp::SIF_R);
        return false;
    }
    LEAF_BLK(mp::SIF_R, 3);
    c->r[A0] = in_word(c, kInHcount, 0xC00001C0u);                           // HCOUNT
    c->r[A0] &= 3;
    c->z = c->r[A0] == 0;
    if (c->z) {
        LEAF_BLK(0xFF9B0150u, 3);
        c->r[A1] = 0;
        c->z = 1;
        c->r[A7] = mov(c, 0xFF9B0A90u);                             // RANDOM_FLASHES
        if (!call_leaf(c, 0xFF9B01C0u, getprc)) return false;
    }
    LEAF_BLK(0xFF9B01C0u, 1);
    leaf_rets(c);
    return true;
}
bool sif(gsp_t *c, Blocks &blk) { return sif_at(c, blk, false); }
bool sif_after(gsp_t *c, Blocks &blk) { return sif_at(c, blk, true); }
// SET_SCROLL_SPEED: a8 <= 16: slowing down - a9 = RUN_SPEED less (16 - |a8|) / 4 halves, TEMP_SPEED = 0 and the
// player's wrestler (process_ptrs) back to standing (start_them_doing_stuff). Then (NO_CHANGE_SCROLL_SPEED):
// WORLDTLX += a9 (doubled while a button is held, a8 one less).
bool start_them(gsp_t *c, Blocks &blk);
constexpr uint32_t SSS_R_START = 0xFF9BB1D0u;
Probe p_sss_slow("SET_SCROLL_SPEED: slowing down");
bool sss_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == mp::SSS_R) goto r;
    if (at == SSS_R_START) goto r_start;
    LEAF_BLK(mp::SSS, 3);
    c->r[A0] = mov(c, c->r[A8]);
    gsp_sub(c, c->r[A0], 16, 0);
    if (!is_gt(c)) {
        hit(p_sss_slow);
        LEAF_BLK(0xFF9BB060u, 13);
        {
            const uint32_t t = c->r[A0];                            // abs
            c->n = static_cast<uint8_t>(t >> 31);
            c->r[A0] = (t >> 31) ? 0u - t : t;
            c->z = c->r[A0] == 0;
            c->v = t == 0x80000000u;
        }
        c->r[A0] = gsp_sub(c, c->r[A0], 16, 0);
        c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);                      // neg
        c->r[A0] = gsp_srl(c, c->r[A0], 2);
        c->r[A0] = gsp_sll(c, c->r[A0], 15);
        c->r[A9] = mov(c, 0x00040000u);                             // RUN_SPEED
        c->r[A9] = gsp_sub(c, c->r[A9], c->r[A0], 0);
        c->r[A0] = 0;                                               // clr
        c->z = 1;
        gsp_st(c, 0x011B43A0u, 1, c->r[A0]);                        // TEMP_SPEED
        push_l(c, c->r[A13]);
        c->r[A13] = mov_ld(c, 0x010F2A60u, 1);                      // process_ptrs
        c->r[A2] = mov(c, 0xFF9BCCB0u);                             // standing_addr
        if (!call_leaf(c, SSS_R_START, start_them)) return false;
    r_start:
        LEAF_BLK(SSS_R_START, 1);
        c->r[A13] = pop_l(c);
    }
    LEAF_BLK(0xFF9BB1E0u, 2);
    c->r[A5] = mov(c, c->r[A9]);
    call_original(c, mp::GABC2, mp::SSS_R);
    return false;
r:
    LEAF_BLK(mp::SSS_R, 1);
    if (!c->z) {
        LEAF_BLK(0xFF9BB230u, 2);
        c->r[A5] = gsp_sll(c, c->r[A5], 1);
        c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    }
    LEAF_BLK(0xFF9BB250u, 4);
    c->r[A4] = mov_ld(c, 0x01000130u, 1);                           // WORLDTLX
    c->r[A4] = gsp_add(c, c->r[A4], c->r[A5], 0);
    gsp_st(c, 0x01000130u, 1, c->r[A4]);
    leaf_rets(c);
    return true;
}
bool sss(gsp_t *c, Blocks &blk) { return sss_at(c, blk, mp::SSS); }
bool sss_after(gsp_t *c, Blocks &blk) { return sss_at(c, blk, mp::SSS_R); }
bool sss_r_start(gsp_t *c, Blocks &blk) { return sss_at(c, blk, SSS_R_START); }

bool progress_scroll_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace mp;
    switch (at) {
    case MP: break;
    case R_BG: goto r_bg;
    case R_SIF: goto r_sif;
    case R_GAB: goto r_gab;
    case R_SSS: goto r_sss;
    case WAKE: goto wake;
    case STILL: goto sp;
    case SP_WAKE: goto sp_wake;
    case SP_R_SIF: goto sp_r_sif;
    case SP_R_GAB: goto sp_r_gab;
    case NST: goto nst;
    default: return false;
    }
    for (;;) {
        hit(p_mp);
        LEAF_BLK(MP, 1);
        call_original(c, BGND_UD1, R_BG);
        return false;
    r_bg:
        LEAF_BLK(R_BG, 3);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A8]);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A9]);
        call_original(c, SIF, R_SIF);
        return false;
    r_sif:
        LEAF_BLK(R_SIF, 3);
        c->r[A9] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A8] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        call_original(c, GABC2, R_GAB);
        return false;
    r_gab:
        LEAF_BLK(R_GAB, 1);
        if (!c->z) {
            continue_original(c, EXIT);
            return false;
        }
        LEAF_BLK(0xFF9BA250u, 1);
        call_original(c, SSS, R_SSS);
        return false;
    r_sss:
        LEAF_BLK(R_SSS, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 2);
        c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
        if (c->n) break;
    }
    continue_original(c, MP_END);
    return false;
    for (;;) {
    sp:
        hit(p_sp);
        LEAF_BLK(STILL, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP, SP_WAKE);
        return false;
    sp_wake:
        LEAF_BLK(SP_WAKE, 2);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A8]);
        call_original(c, SIF, SP_R_SIF);
        return false;
    sp_r_sif:
        LEAF_BLK(SP_R_SIF, 2);
        c->r[A8] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        call_original(c, GABC2, SP_R_GAB);
        return false;
    sp_r_gab:
        LEAF_BLK(SP_R_GAB, 1);
        if (!c->z) {
            continue_original(c, EXIT);
            return false;
        }
        LEAF_BLK(0xFF9BA570u, 2);
        gsp_sub(c, c->r[A8], 80, 0);
        if (c->z) {
            continue_original(c, TAUNTS);
            return false;
        }
    nst:
        LEAF_BLK(NST, 2);
        c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
        if (c->n) break;
    }
    continue_original(c, EXIT);
    return false;
}
template <uint32_t A>
bool progress_scroll_entry(gsp_t *c, Blocks &blk) { return progress_scroll_at(c, blk, A); }

// MOVE_BLOC (a2 = a block of the progress screen, a9 = the step): the block slides a9 (to the right half: its DAG,
// the BOT_RIGHT_2 edge; to the left half: from its left edge, TOP_LEFT_2, the source address moved for the part off
// the screen); B_CTRL bit 31 marks it on the screen.
constexpr uint32_t MOVE_BLOC = 0xFF9AF290u, BOT_RIGHT_2 = 0x011B4720u, TOP_LEFT_2 = 0x011B4700u;
bool move_bloc(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(MOVE_BLOC, 2);
    c->r[A0] = mov_ld(c, c->r[A2] + 0x20, 1);                       // B_SAG
    if (c->z) goto none;
    LEAF_BLK(0xFF9AF2C0u, 3);
    c->r[A0] = mov_ld(c, c->r[A2] + 0x40, 0);                       // B_DAG
    gsp_sub(c, c->r[A0], 200, 0);
    if (!is_lt(c)) {
        LEAF_BLK(0xFF9AF310u, 10);
        c->r[A9] = gsp_sub(c, 0, c->r[A9], 0);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A9], 0);
        c->r[A9] = gsp_sub(c, 0, c->r[A9], 0);
        gsp_st(c, c->r[A2] + 0x40, 0, c->r[A0]);
        c->r[A3] = mov(c, 400);
        c->r[A3] = gsp_sub(c, c->r[A3], c->r[A0], 0);
        c->r[A3] = gsp_sub(c, 0, c->r[A3], 0);
        c->r[A1] = mov_ld(c, BOT_RIGHT_2, 0);
        gsp_sub(c, c->r[A1], c->r[A3], 0);
        if (!is_le(c)) {
            LEAF_BLK(0xFF9AF3F0u, 1);
            gsp_st(c, BOT_RIGHT_2, 0, c->r[A3]);
        }
        LEAF_BLK(0xFF9AF420u, 5);                                   // NO_NEW_BOT_RIGHT
        c->r[A1] = 0;
        c->z = 1;
        c->r[A3] = mov_ld(c, c->r[A2] + 0x60, 0);                   // B_SIZE
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A0], 0);
        c->r[A3] = gsp_sub(c, c->r[A3], 400, 0);
        if (!c->n) {
            LEAF_BLK(0xFF9AF490u, 1);
            c->r[A1] = mov(c, c->r[A3]);
        }
        LEAF_BLK(0xFF9AF4A0u, 3);                                   // NO_SPECIAL_BCTRL
        gsp_st(c, c->r[A2], 0, c->r[A1]);
        gsp_sub(c, c->r[A0], 399, 0);
        if (is_gt(c)) goto not_left;
        LEAF_BLK(0xFF9AF4F0u, 4);
        c->r[A1] = mov_ld(c, c->r[A2], 1);
        c->r[A1] |= 0x80000000u;
        c->z = c->r[A1] == 0;
        gsp_st(c, c->r[A2], 1, c->r[A1]);
        leaf_rets(c);
        return true;
    }
    LEAF_BLK(0xFF9AF570u, 9);                                       // BLOC_ON_LEFT
    c->r[A1] = mov_ld(c, c->r[A2], 0);                              // B_CTRL
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A9], 0);
    c->r[A11] = mov(c, c->r[A0]);
    c->r[A1] = mov_ld(c, c->r[A2] + 0x60, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    c->r[A3] = mov_ld(c, TOP_LEFT_2, 0);
    gsp_sub(c, c->r[A3], c->r[A1], 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF9AF640u, 1);
        gsp_st(c, TOP_LEFT_2, 0, c->r[A1]);
    }
    LEAF_BLK(0xFF9AF670u, 4);                                       // NO_NEW_TOP_LEFT
    c->r[A3] = mov_ld(c, c->r[A2] + 0xA0, 1);                       // B_REAL_SAG
    c->r[A1] = 0;
    c->z = 1;
    c->r[A0] = mov(c, c->r[A0]);
    if (c->n) {
        LEAF_BLK(0xFF9AF6C0u, 7);
        c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A5] = mov_ld(c, c->r[A2] + 0x10, 0);
        c->r[A5] &= 0x7000;
        c->z = c->r[A5] == 0;
        c->r[A5] = gsp_srl(c, c->r[A5], 12);
        gsp_mpyu(c, A1, A5);
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A5], 0);
    }
    LEAF_BLK(0xFF9AF760u, 6);                                       // NO_SPECIAL_BCTRL2
    c->r[A11] = gsp_add(c, c->r[A11], c->r[A1], 0);
    gsp_st(c, c->r[A2] + 0x40, 0, c->r[A11]);
    gsp_st(c, c->r[A2], 0, c->r[A1]);
    c->r[A4] = mov_ld(c, c->r[A2] + 0x60, 0);
    gsp_sub(c, c->r[A1], c->r[A4], 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF9AF7F0u, 5);
        gsp_st(c, c->r[A2] + 0x20, 1, c->r[A3]);
        c->r[A1] = mov_ld(c, c->r[A2], 1);
        c->r[A1] |= 0x80000000u;
        c->z = c->r[A1] == 0;
        gsp_st(c, c->r[A2], 1, c->r[A1]);
        leaf_rets(c);
        return true;
    }
not_left:
    LEAF_BLK(0xFF9AF890u, 4);                                       // NOT_OF_LEFT_SCREEN
    c->r[A1] = mov_ld(c, c->r[A2], 1);
    c->r[A1] = gsp_sll(c, c->r[A1], 1);
    c->r[A1] = gsp_srl(c, c->r[A1], 1);
    gsp_st(c, c->r[A2], 1, c->r[A1]);
none:
    LEAF_BLK(0xFF9AF8F0u, 1);                                       // NO_BLOC_TO_MOVE
    leaf_rets(c);
    return true;
}

// The progress screen opening (OPEN_ACROSS_MORE) and closing (MOVE_ACROSS_MORE): each tick all 14 blocks moved
// (MOVE_BLOC), the edges published (TOP_LEFT / BOT_RIGHT), SLEEPK 1, a8 ticks. What follows: the original.
struct Slide {
    uint32_t top, next, ret, pub, wake, end;
    bool open;                              // open: the edges start at 0; close: from TOP_LEFT / BOT_RIGHT
};
constexpr Slide SL_OPEN{0xFF9AAB40u, 0xFF9AAC00u, 0xFF9AAC20u, 0xFF9AAC50u, 0xFF9AAD30u, 0xFF9AAD50u, true};
constexpr Slide SL_CLOSE{0xFF9AB2F0u, 0xFF9AB3E0u, 0xFF9AB400u, 0xFF9AB430u, 0xFF9AB510u, 0xFF9AB530u, false};
Probe p_slide("progress screen: blocks slide (a tick)");
bool slide_at(gsp_t *c, Blocks &blk, const Slide &s, uint32_t at)
{
    if (at == s.next) goto next;
    if (at == s.ret) goto ret;
    if (at == s.wake) goto wake;
    for (;;) {
        hit(p_slide);
        LEAF_BLK(s.top, s.open ? 5 : 4);
        c->r[A10] = mov(c, 14);                                     // BLOC_TOTAL
        c->r[A2] = mov(c, 0x011B48B0u);                             // PROG_BLOC_START
        if (s.open) {
            c->r[A0] = 0;
            c->z = 1;
            gsp_st(c, BOT_RIGHT_2, 1, c->r[A0]);
            gsp_st(c, TOP_LEFT_2, 1, c->r[A0]);
        } else {
            gsp_st(c, BOT_RIGHT_2, 1, gsp_ld(c, 0x01164130u, 1));
            gsp_st(c, TOP_LEFT_2, 1, gsp_ld(c, 0x01164110u, 1));
        }
        do {
        next:
            LEAF_BLK(s.next, 1);
            if (!call_leaf(c, s.ret, move_bloc)) return false;
        ret:
            LEAF_BLK(s.ret, 2);
            c->r[A2] = gsp_add(c, c->r[A2], 0xC0, 0);              // BLOC_SIZE
        } while (--c->r[A10] != 0);
        LEAF_BLK(s.pub, 4);
        gsp_st(c, 0x01164130u, 1, gsp_ld(c, BOT_RIGHT_2, 1));      // BOT_RIGHT
        gsp_st(c, 0x01164110u, 1, gsp_ld(c, TOP_LEFT_2, 1));       // TOP_LEFT
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, 0xFF818480u, s.wake);
        return false;
    wake:
        LEAF_BLK(s.wake, 2);
        c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
        if (c->z) break;
    }
    continue_original(c, s.end);
    return false;
}
template <bool OPEN, uint32_t A>
bool slide_entry(gsp_t *c, Blocks &blk) { return slide_at(c, blk, OPEN ? SL_OPEN : SL_CLOSE, A); }

// LOOK_FOR_PALS's button count (CHECK_BUT_DOWN / CHECK_BUT_UP: a8 ticks; each press of the block button counts in
// a10), then EXIT_LOOK_FOR_PALS: WHICH_SKIRT_PAL from the count; SUCIDE.
namespace lfp {
constexpr uint32_t DOWN = 0xFF9C2750u, DOWN_WAKE = 0xFF9C2790u, UP_ADD = 0xFF9C2850u, UP = 0xFF9C2860u,
                   UP_WAKE = 0xFF9C28A0u, EXIT = 0xFF9C2950u, SWITCH_ADDR = 0x010F2150u;
}
Probe p_lfp("LOOK_FOR_PALS: a tick");
// dec a8, the block button (Z: up).
void lfp_tick(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    c->r[A0] = mov_ld(c, lfp::SWITCH_ADDR, 1);
    c->r[A0] = in_word(c, kInSwitch, c->r[A0]);
    c->r[A0] &= 0x20;                                               // BLOCK_BUTT
    c->z = c->r[A0] == 0;
}
bool lfp_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace lfp;
    switch (at) {
    case DOWN: goto down;
    case DOWN_WAKE: goto down_wake;
    case UP: goto up;
    case UP_WAKE: goto up_wake;
    case EXIT: goto exit;
    default: return false;
    }
    for (;;) {
        for (;;) {
        down:
            LEAF_BLK(DOWN, 2);
            c->r[A0] = 1;                                           // SLEEPK 1
            call_original(c, 0xFF818480u, DOWN_WAKE);
            return false;
        down_wake:
            hit(p_lfp);
            LEAF_BLK(DOWN_WAKE, 5);
            lfp_tick(c);
            if (c->z) break;                                        // up: CHECK_BUT_UP_ADD
            LEAF_BLK(0xFF9C2820u, 2);
            c->r[A8] = mov(c, c->r[A8]);
            if (is_p(c)) continue;
            LEAF_BLK(0xFF9C2840u, 1);
            goto exit;
        }
        LEAF_BLK(UP_ADD, 1);
        c->r[A10] = gsp_add(c, c->r[A10], 1, 0);
        for (;;) {
        up:
            LEAF_BLK(UP, 2);
            c->r[A0] = 1;
            call_original(c, 0xFF818480u, UP_WAKE);
            return false;
        up_wake:
            hit(p_lfp);
            LEAF_BLK(UP_WAKE, 5);
            lfp_tick(c);
            if (!c->z) break;                                       // down again: CHECK_BUT_DOWN
            LEAF_BLK(0xFF9C2930u, 2);
            c->r[A8] = mov(c, c->r[A8]);
            if (!is_p(c)) goto exit;
        }
    }
exit:
    LEAF_BLK(EXIT, 6);
    c->r[A10] &= 7;
    c->z = c->r[A10] == 0;
    c->r[A10] = gsp_sll(c, c->r[A10], 4);
    c->r[A10] = gsp_add(c, c->r[A10], 0xFF9C2A30u, 0);              // WHICH_SKIRT_PALLETE
    c->r[A0] = mov_ld(c, c->r[A10], 0);
    gsp_st(c, 0x0110B290u, 0, c->r[A0]);                            // WHICH_SKIRT_PAL
    c->pc = 0xFF8185E0u;                                            // SUCIDE
    return false;
}
template <uint32_t A>
bool lfp_entry(gsp_t *c, Blocks &blk) { return lfp_at(c, blk, A); }

// DO_CROWD_FLASH (a8 = the flash object): hidden (y - 250) for 1..81 ticks, then shown and its animation played
// (setup_back_anim, JSRP ANIM_CROWD), again.
namespace dcf {
constexpr uint32_t TOP = 0xFF9B1460u, R_RND = 0xFF9B1510u, WAKE = 0xFF9B1550u, R_SETUP = 0xFF9B15A0u,
                   BACK = 0xFF9B1670u;
}
Probe p_dcf("DO_CROWD_FLASH: a flash");
bool crowd_flash_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace dcf;
    switch (at) {
    case TOP: break;
    case R_RND: goto r_rnd;
    case WAKE: goto wake;
    case R_SETUP: goto r_setup;
    case BACK: goto back;
    default: return false;
    }
    for (;;) {
        hit(p_dcf);
        LEAF_BLK(TOP, 5);
        c->r[A0] = mov_ld(c, c->r[A8] + 0xB0, 0);                   // OYPOS
        c->r[A0] = gsp_sub(c, c->r[A0], 250, 0);
        gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A0]);
        c->r[A0] = mov(c, 80);
        if (!call_leaf(c, R_RND, rndrng0)) return false;
    r_rnd:
        LEAF_BLK(R_RND, 2);
        c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
        call_original(c, 0xFF818480u, WAKE);                        // PRCSLP a0
        return false;
    wake:
        LEAF_BLK(WAKE, 2);
        c->r[A1] = mov(c, 0xFF9B1B70u);                             // CROWD_FLASH_ANIM
        call_original(c, 0xFF9B1210u, R_SETUP);                     // callr setup_back_anim
        return false;
    r_setup:
        LEAF_BLK(R_SETUP, 7);
        c->r[A0] = mov_ld(c, c->r[A8] + 0xB0, 0);
        c->r[A0] = gsp_add(c, c->r[A0], 250, 0);
        gsp_st(c, c->r[A8] + 0xB0, 0, c->r[A0]);
        c->r[A7] = gsp_add(c, 0xFF9B1610u, 0x60, 0);                // JSRP ANIM_CROWD
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->pc = 0xFF9B16A0u;
        return false;
    back:
        LEAF_BLK(BACK, 1);                                          // jauc DO_CROWD_FLASH
    }
}
template <uint32_t A>
bool crowd_flash_entry(gsp_t *c, Blocks &blk) { return crowd_flash_at(c, blk, A); }

// PROGRESS.ASM DO_JASON_CROWD / DO_TONY_CROWD / DO_VOGEL_CROWD (called from the back animations): on the progress
// screen (INPREGAME2) a DO_*_CROWD_MOVE process for the object a0. a0, a1, a7, a8 kept.
// DO_*_CROWD_MOVE (a process, a8 = the object): 1..80 ticks, then one of its two animations (dirqcnt bit 0) through
// setup_back_anim and ANIM_CROWD (JSRP); again. The three are laid out alike.
struct Crowd {
    uint32_t start, move, anim1, anim2;
};
constexpr Crowd JASON{0xFF9B1C10u, 0xFF9B1D40u, 0xFF9B1F40u, 0xFF9B2070u},
    TONY{0xFF9B2260u, 0xFF9B2390u, 0xFF9B2590u, 0xFF9B26F0u},
    VOGEL{0xFF9B2910u, 0xFF9B2A40u, 0xFF9B2C40u, 0xFF9B2D70u};
constexpr uint32_t INPREGAME2 = 9, CROWD_GAMSTATE = 0x010F27E0u;
Probe p_crowd_start("DO_*_CROWD: a crowd mover"), p_crowd_move("DO_*_CROWD_MOVE: a move"),
    p_do_flash("DO_FLASH: a crowd flash");
void mmtm_sp(gsp_t *c, std::initializer_list<int> regs)
{
    for (const int r : regs) {
        c->r[GSP_SP] -= 32;
        gsp_wr(c, c->r[GSP_SP], 32, c->r[r]);
    }
}
void mmfm_sp(gsp_t *c, std::initializer_list<int> regs)
{
    for (const int r : regs) {
        c->r[r] = gsp_rd(c, c->r[GSP_SP], 32);
        c->r[GSP_SP] += 32;
    }
}
template <const Crowd &K>
bool crowd_start_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == K.start + 0x100) goto back;
    if (at != K.start) return false;
    LEAF_BLK(K.start, 4);
    mmtm_sp(c, {A0, A1, A7, A8});
    c->r[A8] = mov_ld(c, CROWD_GAMSTATE, 0);
    gsp_sub(c, c->r[A8], INPREGAME2, 0);
    if (c->z) {
        hit(p_crowd_start);
        LEAF_BLK(K.start + 0x80, 4);
        c->r[A8] = mov(c, c->r[A0]);
        c->r[A1] = 0;                                               // clr
        c->z = 1;
        c->r[A7] = mov(c, K.move);
        if (!call_leaf(c, K.start + 0x100, getprc)) return false;
    }
back:
    LEAF_BLK(K.start + 0x100, 2);                                   // *_NO_DO_THIS
    mmfm_sp(c, {A8, A7, A1, A0});
    leaf_rets(c);
    return true;
}
template <const Crowd &K, uint32_t A>
bool crowd_start_entry(gsp_t *c, Blocks &blk) { return crowd_start_at<K>(c, blk, A); }

template <const Crowd &K>
bool crowd_move_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at - K.move) {
    case 0: break;
    case 0x50: goto r_rnd;
    case 0x90: goto wake;
    case 0x160: goto r_setup;
    case 0x1D0: goto back;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(K.move, 2);
        c->r[A0] = mov(c, 80);
        if (!call_leaf(c, K.move + 0x50, rndrng0)) return false;
    r_rnd:
        LEAF_BLK(K.move + 0x50, 2);
        c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
        call_original(c, 0xFF818480u, K.move + 0x90);              // PRCSLP a0
        return false;
    wake:
        hit(p_crowd_move);
        LEAF_BLK(K.move + 0x90, 4);
        c->r[A1] = mov(c, K.anim1);
        c->r[A0] = mov_ld(c, 0x0105C260u, 0);                       // dirqcnt
        c->r[A0] = gsp_srl(c, c->r[A0], 1);
        if (c->c) {
            LEAF_BLK(K.move + 0x110, 1);
            c->r[A1] = mov(c, K.anim2);
        }
        LEAF_BLK(K.move + 0x140, 1);                                // *_CROWD_SET: callr setup_back_anim
        call_original(c, 0xFF9B1210u, K.move + 0x160);
        return false;
    r_setup:
        LEAF_BLK(K.move + 0x160, 4);                                // JSRP ANIM_CROWD
        c->r[A7] = gsp_add(c, K.move + 0x170, 0x60, 0);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->pc = 0xFF9B16A0u;
        return false;
    back:
        LEAF_BLK(K.move + 0x1D0, 1);                                // jauc DO_*_CROWD_MOVE
    }
}
template <const Crowd &K, uint32_t A>
bool crowd_move_entry(gsp_t *c, Blocks &blk) { return crowd_move_at<K>(c, blk, A); }

// DO_FLASH (called from the back animations): unless reduce_bog, on the progress screen a DO_CROWD_FLASH process for
// the object a0. a0, a1, a7, a8 kept.
constexpr uint32_t DO_FLASH = 0xFF9B12F0u, DO_FLASH_BACK = 0xFF9B1430u;
bool do_flash_at(gsp_t *c, Blocks &blk, bool resume)
{
    if (resume) goto back;
    LEAF_BLK(DO_FLASH, 2);
    c->r[A14] = mov_ld(c, 0x010F43F0u, 0);                          // reduce_bog
    if (c->z) {
        LEAF_BLK(0xFF9B1330u, 4);
        mmtm_sp(c, {A0, A1, A7, A8});
        c->r[A8] = mov_ld(c, CROWD_GAMSTATE, 0);
        gsp_sub(c, c->r[A8], INPREGAME2, 0);
        if (c->z) {
            hit(p_do_flash);
            LEAF_BLK(0xFF9B13B0u, 4);
            c->r[A8] = mov(c, c->r[A0]);
            c->r[A1] = 0;
            c->z = 1;
            c->r[A7] = mov(c, 0xFF9B1460u);                         // DO_CROWD_FLASH
            if (!call_leaf(c, DO_FLASH_BACK, getprc)) return false;
        }
    back:
        LEAF_BLK(DO_FLASH_BACK, 1);                                 // NO_DO_THIS
        mmfm_sp(c, {A8, A7, A1, A0});
    }
    LEAF_BLK(0xFF9B1450u, 1);
    leaf_rets(c);
    return true;
}
bool do_flash(gsp_t *c, Blocks &blk) { return do_flash_at(c, blk, false); }
bool do_flash_back(gsp_t *c, Blocks &blk) { return do_flash_at(c, blk, true); }

// start_them_doing_stuff (a13 = a wrestler on the get ready / progress screens, a2 = a table of [legs, torso] script
// pairs by WRESTLERNUM): normal animation speed, both scripts started (change_anim1a / change_anim2a).
constexpr uint32_t START_THEM = 0xFF9BC900u, START_THEM_R1 = 0xFF9BC9D0u;
Probe p_start_them("start_them_doing_stuff");
bool start_them_at(gsp_t *c, Blocks &blk, bool resume)
{
    if (resume) goto r1;
    hit(p_start_them);
    LEAF_BLK(START_THEM, 8);
    c->r[A0] = mov(c, 0x100);
    gsp_st(c, c->r[A13] + 0x650, 0, c->r[A0]);                      // ANI_SPEED
    c->r[A1] = mov_ld(c, c->r[A13] + 0x590, 0);                     // WRESTLERNUM
    c->r[A1] = gsp_sll(c, c->r[A1], 6);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A2], 0);
    c->r[A0] = mov_ld(c, c->r[A1], 1);
    c->r[A1] += c->fs[1];
    push_l(c, c->r[A1]);
    if (!call_leaf(c, START_THEM_R1, change_anim1a)) return false;
r1:
    LEAF_BLK(START_THEM_R1, 3);
    c->r[A1] = pop_l(c);
    c->r[A0] = mov_ld(c, c->r[A1], 1);
    c->r[A1] += c->fs[1];
    if (!call_leaf(c, 0xFF9BCA20u, change_anim2a)) return false;
    LEAF_BLK(0xFF9BCA20u, 1);
    leaf_rets(c);
    return true;
}
bool start_them(gsp_t *c, Blocks &blk) { return start_them_at(c, blk, false); }
bool start_them_r1(gsp_t *c, Blocks &blk) { return start_them_at(c, blk, true); }

// SCREEN.ASM LINES (WHICH_SCREEN during the line transition): 6 bars (DISPLAY_LINE each: its x / width from the
// LINE_START table, the bar image clipped at the screen edge, dma_it_out); a14 steps 43 rows a bar.
constexpr uint32_t LINES_A = 0xFF9A9010u, DISPLAY_LINE = 0xFF9A9170u, LINE_START = 0x01164350u;
bool display_line(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(DISPLAY_LINE, 4);
    c->r[A11] = mov_ld(c, 0xFF9A5570u, 1);                          // HORZTRN1+40h
    c->r[A0] = mov(c, c->r[A2]);
    c->r[A0] = gsp_srl(c, c->r[A0], 1);
    if (c->c) {
        LEAF_BLK(0xFF9A91D0u, 1);
        c->r[A11] = mov_ld(c, 0xFF9A5600u, 1);                      // HORZTRN2+40h
    }
    LEAF_BLK(0xFF9A9200u, 7);                                       // GOT_RIGHT_BAR
    c->r[A0] = mov_ld(c, c->r[A3], 1);
    c->r[A3] += c->fs[1];
    c->r[A0] = gsp_srl(c, c->r[A0], 16);
    c->r[A10] = (c->r[A10] & 0xFFFF0000u) | (c->r[A0] & 0xFFFFu);  // movx
    c->r[A10] = (c->r[A10] & 0xFFFFu) | (c->r[A14] & 0xFFFF0000u); // movy
    c->r[A0] = mov_ld(c, c->r[A3], 1);
    c->r[A3] += c->fs[1];
    c->r[A0] = gsp_sra(c, c->r[A0], 16);
    if (!c->z) {
        LEAF_BLK(0xFF9A9270u, 1);
        if (!c->n) {
            LEAF_BLK(0xFF9A9280u, 7);
            c->r[A1] = mov(c, 400);
            c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
            c->r[A12] = (c->r[A12] & 0xFFFF0000u) | (c->r[A1] & 0xFFFFu);
            c->r[A6] = mov(c, c->r[A2]);
            c->r[A0] = mov_ld(c, LINE_START, 1);
            gsp_sub(c, c->r[A0], 0x01164150u, 0);                   // LINE_1
            if (!c->z) {
                LEAF_BLK(0xFF9A9340u, 1);
                c->r[A6] = gsp_sub(c, c->r[A6], 1, 0);
            }
            LEAF_BLK(0xFF9A9350u, 2);                               // WHICH_SIDE_CLIP
            c->r[A6] = gsp_srl(c, c->r[A6], 1);
            if (!c->c) {
                LEAF_BLK(0xFF9A9370u, 4);
                c->r[A6] = mov(c, c->r[A1]);
                c->r[A1] = gsp_sll(c, c->r[A1], 2);
                c->r[A6] = gsp_add(c, c->r[A6], c->r[A1], 0);
                c->r[A11] = gsp_add(c, c->r[A11], c->r[A6], 0);
            }
            LEAF_BLK(0xFF9A93B0u, 1);                               // NO_SHIFT_CLIP
            if (!call_leaf(c, 0xFF9A93D0u, dma_it_out)) return false;
        }
    }
    LEAF_BLK(0xFF9A93D0u, 2);                                       // NO_DISPLAY_LINE
    c->r[A14] = gsp_add(c, c->r[A14], 0x002B0000u, 0);
    leaf_rets(c);
    return true;
}
// NO_DISPLAY_LINE from its entry (dma_it_out handed over and came back here).
bool display_line_tail(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF9A93D0u, 2);
    c->r[A14] = gsp_add(c, c->r[A14], 0x002B0000u, 0);
    leaf_rets(c);
    return true;
}

// DO_SET_IMAGE_AND_FLASH (a process): each tick BGND_UD1 and SET_IMAGE_AND_FLASH, SLOOP 1 back here.
constexpr uint32_t DSIF = 0xFF9B8B80u, DSIF_R1 = 0xFF9B8BB0u, DSIF_R2 = 0xFF9B8BE0u;
bool dsif_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DSIF:
        LEAF_BLK(DSIF, 1);
        call_original(c, 0xFF819F80u, DSIF_R1);                     // BGND_UD1
        return false;
    case DSIF_R1:
        LEAF_BLK(DSIF_R1, 1);
        call_original(c, 0xFF9B00B0u, DSIF_R2);                     // SET_IMAGE_AND_FLASH
        return false;
    case DSIF_R2:
        LEAF_BLK(DSIF_R2, 3);
        c->r[A0] = 1;                                               // movk: SLOOP 1
        c->r[A7] = mov(c, DSIF);
        c->pc = 0xFF818490u;                                        // PRCLSP
        return false;
    default: return false;
    }
}
template <uint32_t A>
bool dsif_entry(gsp_t *c, Blocks &blk) { return dsif_at(c, blk, A); }

// SCREEN.ASM MOVE_LINE (a process per bar; a10 = the bar 1..6, a11 = the step: > 0 opening, < 0 closing, a8 ticks).
// Closing: the edge (TOP_LEFT / BOT_RIGHT, by WHICH_WAY) moves to the bar first. Then EXPAND_LINE: every other bar
// (a10 odd) moves its x, every bar grows by a11; SLEEPK 1, a8 ticks. The end: opened - the bar solid and the edge
// past it; closed - the bar gone. SUCIDE.
constexpr uint32_t MOVE_LINE = 0xFF9A8A60u, EXPAND = 0xFF9A8C70u, EXPAND_NM = 0xFF9A8CD0u, EXPAND_WAKE = 0xFF9A8D60u,
                   LINE_1 = 0x01164150u, WHICH_WAY = 0x01164370u, TOP_LEFT = 0x01164110u, BOT_RIGHT = 0x01164130u;
Probe p_expand("EXPAND_LINE: a tick"), p_move_line("MOVE_LINE: a bar"), p_line_solid("MOVE_LINE: the bar solid");
bool expand_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == EXPAND) goto top;
    if (at == EXPAND_NM) goto nm;
    if (at == EXPAND_WAKE) goto wake;
    hit(p_move_line);
    LEAF_BLK(MOVE_LINE, 2);
    c->r[A11] = mov(c, c->r[A11]);
    if (!c->n) {
        LEAF_BLK(0xFF9A8A80u, 2);
        c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);                    // dec
    } else {
        LEAF_BLK(0xFF9A8AA0u, 6);                                   // NO_DEC_A10
        c->r[A7] = mov(c, 43);
        c->r[A10] = gsp_sub(c, c->r[A10], 1, 0);
        gsp_mpys(c, A10, A7);
        c->r[A10] = gsp_add(c, c->r[A10], 1, 0);
        c->r[A0] = mov_ld(c, WHICH_WAY, 0);
        if (c->n) {
            LEAF_BLK(0xFF9A8B30u, 7);                               // LINES_OPEN_UP
            c->r[A7] = gsp_add(c, c->r[A7], 43, 0);
            c->r[A0] = mov(c, 254);
            c->r[A0] = gsp_sub(c, c->r[A0], c->r[A7], 0);
            c->r[A0] = gsp_sll(c, c->r[A0], 16);
            c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
            gsp_st(c, BOT_RIGHT, 1, c->r[A0]);
        } else {
            LEAF_BLK(0xFF9A8BE0u, 2);                               // LINES_OPEN_DOWN
            c->r[A7] = gsp_sll(c, c->r[A7], 16);
            gsp_st(c, TOP_LEFT, 1, c->r[A7]);
        }
    }
    LEAF_BLK(0xFF9A8C20u, 3);                                       // A10_POINTS_AT_START_LINE
    c->r[A9] = mov(c, c->r[A10]);
    c->r[A9] = gsp_sll(c, c->r[A9], 6);
    c->r[A9] = gsp_add(c, c->r[A9], LINE_1, 0);
    for (;;) {
    top:
        hit(p_expand);
        LEAF_BLK(EXPAND, 3);
        c->r[A0] = mov(c, c->r[A10]);
        c->r[A0] = gsp_srl(c, c->r[A0], 1);
        if (c->c) {
            LEAF_BLK(0xFF9A8CA0u, 3);
            c->r[A0] = mov_ld(c, c->r[A9], 1);
            c->r[A0] = gsp_sub(c, c->r[A0], c->r[A11], 0);
            gsp_st(c, c->r[A9], 1, c->r[A0]);
        }
    nm:
        LEAF_BLK(EXPAND_NM, 5);                                     // NO_MOVE_LINE_X
        c->r[A0] = mov_ld(c, c->r[A9] + 0x20, 1);
        c->r[A0] = gsp_add(c, c->r[A0], c->r[A11], 0);
        gsp_st(c, c->r[A9] + 0x20, 1, c->r[A0]);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, 0xFF818480u, EXPAND_WAKE);
        return false;
    wake:
        LEAF_BLK(EXPAND_WAKE, 1);
        if (--c->r[A8] == 0) break;                                 // dsjs a8,EXPAND_LINE
    }
    LEAF_BLK(0xFF9A8D70u, 2);
    c->r[A11] = mov(c, c->r[A11]);
    if (c->n) {
        LEAF_BLK(0xFF9A8D90u, 3);
        c->r[A0] = 0;                                               // clr
        c->z = 1;
        gsp_st(c, c->r[A9] + 0x20, 1, c->r[A0]);
    } else {
        hit(p_line_solid);
        LEAF_BLK(0xFF9A8DF0u, 8);                                   // SET_LINES_SOLID
        c->r[A0] = 0;
        c->z = 1;
        gsp_st(c, c->r[A9], 1, c->r[A0]);
        c->r[A0] = mov(c, 0x01900000u);                             // [400,0]
        gsp_st(c, c->r[A9] + 0x20, 1, c->r[A0]);
        c->r[A7] = mov(c, 43);
        gsp_mpys(c, A10, A7);
        c->r[A0] = mov_ld(c, WHICH_WAY, 0);
        if (!c->n) {
            LEAF_BLK(0xFF9A8ED0u, 6);                               // LINES_CLOSE_UP
            c->r[A0] = mov(c, 254);
            c->r[A0] = gsp_sub(c, c->r[A0], c->r[A7], 0);
            c->r[A0] = gsp_sll(c, c->r[A0], 16);
            c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
            gsp_st(c, BOT_RIGHT, 1, c->r[A0]);
        } else {
            LEAF_BLK(0xFF9A8F80u, 4);                               // LINES_CLOSE_DOWN
            c->r[A7] = gsp_add(c, c->r[A7], 43, 0);
            c->r[A7] = gsp_sll(c, c->r[A7], 16);
            gsp_st(c, TOP_LEFT, 1, c->r[A7]);
        }
    }
    c->pc = SUCIDE_A;
    return false;
}
template <uint32_t A>
bool expand_entry(gsp_t *c, Blocks &blk) { return expand_at(c, blk, A); }

// SET_INITIAL_LINES (a3 = x, a0 / a1 = the widths; 4 x [a3, a0, a1, a0] from LINE_1), WHICH_SCREEN = LINES.
bool set_initial_lines(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF9A88C0u, 20);
    c->r[A2] = mov(c, LINE_1);
    for (int i = 0; i < 4; ++i)
        for (const int r : {A3, A0, A1, A0}) {
            gsp_st(c, c->r[A2], 1, c->r[r]);
            c->r[A2] += c->fs[1];
        }
    c->r[A1] = mov(c, LINES_A);
    gsp_st(c, 0x011640F0u, 1, c->r[A1]);                            // WHICH_SCREEN
    leaf_rets(c);
    return true;
}

// OPEN_SCREEN_LINE / CLOSE_SCREEN_LINE (JSRP; a8 = the ticks a bar takes, a9 = the ticks between bars, its sign the
// direction): the bars laid out (opening: full, the edge at the far side; closing: none, the speed halved in the
// attract mode or while a button is held), then DO_LINES: a MOVE_LINE process per bar (with the sound outside the
// attract mode), a9 ticks apart; then the rest of the time, WHICH_SCREEN = DUMRETS, the edges cleared, the palettes
// cleaned after closing; RETP.
namespace sl {
constexpr uint32_t OPEN = 0xFF9A7DB0u, O_R_PAL = 0xFF9A7E40u, O_R_INIT = 0xFF9A7F40u, CLOSE = 0xFF9A80A0u,
                   C_R_BUT = 0xFF9A8130u, C_R_PAL = 0xFF9A81E0u, C_R_INIT = 0xFF9A82E0u, R_SND1 = 0xFF9A8430u,
                   R_GP1 = 0xFF9A84A0u, WAKE1 = 0xFF9A84F0u, R_SND2 = 0xFF9A85F0u, R_GP2 = 0xFF9A8660u,
                   WAKE2 = 0xFF9A86B0u, EXIT_WAKE = 0xFF9A8720u, R_CLEAN = 0xFF9A8890u, WHAT_SPEED = 0x011B77B0u,
                   WHICH_PAL = 0x01164390u, HORZTRN1P = 0xFFD0D200u, GAMSTATE = 0x010F27E0u, GABC2 = 0xFF814420u,
                   PAL_CLEAN = 0xFF814CB0u, PRCSLP = 0xFF818480u, DUMRETS = 0xFF9A6BF0u;
}
Probe p_sl_open("OPEN_SCREEN_LINE"), p_sl_close("CLOSE_SCREEN_LINE"), p_sl_bar("DO_LINES: a bar"),
    p_sl_clean("CLOSE_SCREEN_LINE: the palettes cleaned");
bool screen_line_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace sl;
    bool up = false;                                                // #BOTTOM_UP
    switch (at) {
    case OPEN: break;
    case O_R_PAL: goto o_r_pal;
    case O_R_INIT: goto o_r_init;
    case CLOSE: goto close;
    case C_R_BUT: goto c_r_but;
    case C_R_PAL: goto c_r_pal;
    case C_R_INIT: goto c_r_init;
    case R_SND1: goto r_snd;
    case R_GP1: goto r_gp;
    case WAKE1: goto wake;
    case R_SND2: up = true; goto r_snd;
    case R_GP2: up = true; goto r_gp;
    case WAKE2: up = true; goto wake;
    case EXIT_WAKE: goto exit_wake;
    case R_CLEAN: goto r_clean;
    default: return false;
    }
    hit(p_sl_open);
    LEAF_BLK(OPEN, 3);
    c->r[A8] = mov_ld(c, WHAT_SPEED, 0);
    c->r[A0] = mov(c, HORZTRN1P);
    if (!call_leaf(c, O_R_PAL, pal_getf_leaf)) return false;
o_r_pal:
    LEAF_BLK(O_R_PAL, 7);
    gsp_st(c, WHICH_PAL, 0, c->r[A0]);
    c->r[A0] = mov(c, LINE_1 + 0x40);
    gsp_st(c, LINE_START, 1, c->r[A0]);
    c->r[A1] = 0;
    c->r[A3] = 0;
    c->z = 1;
    c->r[A0] = mov(c, 0x01900000u);
    if (!call_leaf(c, O_R_INIT, set_initial_lines)) return false;
o_r_init:
    LEAF_BLK(O_R_INIT, 5);
    c->r[A11] = mov(c, 0x01900000u);
    gsp_divs(c, A8, A11);
    c->r[A11] = gsp_sub(c, 0, c->r[A11], 0);                        // neg
    c->r[A9] = mov(c, c->r[A9]);
    if (!c->n) {
        LEAF_BLK(0xFF9A7FB0u, 3);
        c->r[A10] = mov(c, 0x00FE0000u);
        gsp_st(c, TOP_LEFT, 1, c->r[A10]);
    } else {
        LEAF_BLK(0xFF9A8020u, 4);                                   // #SET_BOT_RIGHT
        c->r[A10] = mov(c, 0x00FE0000u);
        c->r[A10] = gsp_sub(c, 0, c->r[A10], 0);
        gsp_st(c, BOT_RIGHT, 1, c->r[A10]);
    }
    goto do_lines;

close:
    hit(p_sl_close);
    LEAF_BLK(CLOSE, 3);
    c->r[A14] = mov_ld(c, GAMSTATE, 0);
    gsp_sub(c, c->r[A14], 1, 0);                                    // cmpi INAMODE
    if (!c->z) {
        LEAF_BLK(0xFF9A8100u, 1);
        call_original(c, GABC2, C_R_BUT);
        return false;
    c_r_but:
        LEAF_BLK(C_R_BUT, 1);
        if (c->z) goto reg_spd;
    }
    LEAF_BLK(0xFF9A8140u, 1);                                       // MAKE_IT_FAST
    c->r[A8] = gsp_srl(c, c->r[A8], 1);
reg_spd:
    LEAF_BLK(0xFF9A8150u, 3);
    gsp_st(c, WHAT_SPEED, 0, c->r[A8]);
    c->r[A0] = mov(c, HORZTRN1P);
    if (!call_leaf(c, C_R_PAL, pal_getf_leaf)) return false;
c_r_pal:
    LEAF_BLK(C_R_PAL, 7);
    gsp_st(c, WHICH_PAL, 0, c->r[A0]);
    c->r[A0] = mov(c, LINE_1);
    gsp_st(c, LINE_START, 1, c->r[A0]);
    c->r[A0] = 0;
    c->r[A3] = 0;
    c->z = 1;
    c->r[A1] = mov(c, 0x01900000u);
    if (!call_leaf(c, C_R_INIT, set_initial_lines)) return false;
c_r_init:
    LEAF_BLK(C_R_INIT, 2);
    c->r[A11] = mov(c, 0x01900000u);
    gsp_divs(c, A8, A11);

do_lines:
    LEAF_BLK(0xFF9A8320u, 3);                                       // DO_LINES
    gsp_st(c, WHICH_WAY, 0, c->r[A9]);
    c->r[A9] = mov(c, c->r[A9]);
    if (c->n) {
        LEAF_BLK(0xFF9A8370u, 2);
        c->r[A9] = gsp_sub(c, 0, c->r[A9], 0);
        c->r[A10] = 1;                                              // movk
    } else {
        up = true;
        LEAF_BLK(0xFF9A8540u, 1);                                   // #BOTTOM_UP
        c->r[A10] = 6;
    }
    for (;;) {
        hit(p_sl_bar);
        LEAF_BLK(up ? 0xFF9A8550u : 0xFF9A8390u, 3);                // #NEXT_LINE1 / 2
        c->r[A0] = mov_ld(c, GAMSTATE, 0);
        gsp_sub(c, c->r[A0], 1, 0);                                 // cmpi INAMODE
        if (!c->z) {
            LEAF_BLK(up ? 0xFF9A85B0u : 0xFF9A83F0u, 2);
            c->r[A0] = 18;                                          // movk
            if (!call_leaf(c, up ? R_SND2 : R_SND1, triple_sound)) return false;
        }
    r_snd:
        LEAF_BLK(up ? R_SND2 : R_SND1, 3);                          // NO_SOUNDS
        c->r[A1] = 0;
        c->z = 1;
        c->r[A7] = mov(c, MOVE_LINE);
        if (!call_leaf(c, up ? R_GP2 : R_GP1, getprc)) return false;
    r_gp:
        LEAF_BLK(up ? R_GP2 : R_GP1, 2);
        c->r[A0] = mov(c, c->r[A9]);
        if (!c->z) {
            LEAF_BLK(up ? 0xFF9A8680u : 0xFF9A84C0u, 1);
            call_original(c, PRCSLP, up ? WAKE2 : WAKE1);
            return false;
        }
    wake:
        if (up) {
            LEAF_BLK(WAKE2, 1);                                     // #NO_SLEEP_BETWEEN2
            if (--c->r[A10] == 0) break;                            // dsjs a10
        } else {
            LEAF_BLK(WAKE1, 3);                                     // #NO_SLEEP_BETWEEN1
            c->r[A10] = gsp_add(c, c->r[A10], 1, 0);
            gsp_sub(c, c->r[A10], 7, 0);
            if (c->z) {
                LEAF_BLK(0xFF9A8530u, 1);
                break;
            }
        }
    }
    LEAF_BLK(0xFF9A86C0u, 4);                                       // EXIT_CLOSE_LINE
    c->r[A0] = mov(c, c->r[A8]);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A9], 0);
    c->r[A0] = gsp_add(c, c->r[A0], 2, 0);
    call_original(c, PRCSLP, EXIT_WAKE);
    return false;
exit_wake:
    LEAF_BLK(EXIT_WAKE, 8);
    c->r[A1] = mov(c, DUMRETS);
    gsp_st(c, 0x011640F0u, 1, c->r[A1]);                            // WHICH_SCREEN
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, TOP_LEFT, 1, c->r[A1]);
    gsp_st(c, BOT_RIGHT, 1, c->r[A1]);
    c->r[A1] = mov_ld(c, LINE_START, 1);
    gsp_sub(c, c->r[A1], LINE_1, 0);
    if (!c->z) {
        hit(p_sl_clean);
        LEAF_BLK(0xFF9A8860u, 1);
        call_original(c, PAL_CLEAN, R_CLEAN);
        return false;
    }
r_clean:
    LEAF_BLK(R_CLEAN, 2);                                           // NO_CLEAR_OUT_PALS: RETP
    {
        const uint32_t t = gsp_rd(c, c->r[A12], 32);
        c->r[A12] += 32;
        c->r[A7] = 0xFF9A88C0u;                                     // exgpc a7
        c->pc = t;
    }
    return false;
}
template <uint32_t A>
bool screen_line_entry(gsp_t *c, Blocks &blk) { return screen_line_at(c, blk, A); }

// SHAKE_MY_WORLD (a process): SCREEN_SHAKE from SHAKE_TABLE, each [offset, ticks] in turn; then 0, SUCIDE.
namespace shk {
constexpr uint32_t TOP = 0xFF9AB730u, LOOP = 0xFF9AB760u, WAKE = 0xFF9AB7F0u, SHAKE_TABLE = 0xFF9AB870u;
}
Probe p_shake("SHAKE_MY_WORLD: a step");
bool shake_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace shk;
    switch (at) {
    case TOP:
        LEAF_BLK(TOP, 1);
        c->r[A8] = mov(c, SHAKE_TABLE);
        break;
    case LOOP: break;
    case WAKE:
        LEAF_BLK(WAKE, 1);                                          // jruc SHAKE_IT_BABY
        break;
    default: return false;
    }
    LEAF_BLK(LOOP, 2);                                              // SHAKE_IT_BABY
    c->r[A1] = mov_ld(c, c->r[A8], 1);
    c->r[A8] += c->fs[1];
    if (!c->z) {
        hit(p_shake);
        LEAF_BLK(0xFF9AB780u, 3);
        gsp_st(c, SCREEN_SHAKE, 1, c->r[A1]);
        c->r[A0] = mov_ld(c, c->r[A8], 1);
        c->r[A8] += c->fs[1];
        call_original(c, 0xFF818480u, WAKE);                        // PRCSLP
        return false;
    }
    LEAF_BLK(0xFF9AB800u, 3);                                       // END_SHAKE
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, SCREEN_SHAKE, 1, c->r[A1]);
    c->pc = SUCIDE_A;
    return false;
}
template <uint32_t A>
bool shake_entry(gsp_t *c, Blocks &blk) { return shake_at(c, blk, A); }

bool lines_at(gsp_t *c, Blocks &blk, bool resume);
bool lines(gsp_t *c, Blocks &blk) { return lines_at(c, blk, false); }
bool lines_resume(gsp_t *c, Blocks &blk) { return lines_at(c, blk, true); }    // back from DISPLAY_LINE
bool lines_at(gsp_t *c, Blocks &blk, bool resume)
{
    if (resume) goto back;
    LEAF_BLK(LINES_A, 8);
    c->r[A5] = mov(c, 0x01000100u);
    c->r[A8] = 0;
    c->z = 1;
    c->r[A8] = mov_ld(c, 0x01164390u, 0);                           // which_pal
    c->r[A9] = mov(c, 0x002B0190u);
    c->r[A12] = mov(c, 0xD0020000u);
    c->r[A14] = 0;
    c->z = 1;
    c->r[A3] = mov_ld(c, LINE_START, 1);
    c->r[A2] = 6;                                                   // movk
    do {
        LEAF_BLK(0xFF9A9130u, 1);                                   // DO_NEXT_LINE
        if (!call_leaf(c, 0xFF9A9150u, display_line)) return false;
    back:
        LEAF_BLK(0xFF9A9150u, 1);
    } while (--c->r[A2] != 0);
    LEAF_BLK(0xFF9A9160u, 1);
    leaf_rets(c);
    return true;
}

}  // namespace

bool register_progress_screen(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"dma_it_out", DMA_IT_OUT}, {"BLAST_OUT_PROGRESS_TRANS", BLAST}, {"BLAST_NEXT_BLOC", BLAST_NEXT},
        {"IGNORE_BLOCK", IGNORE_BLOCK}, {"MOVE_BITS", MOVE_BITS}, {"PRCLSP", PRCLSP_A}, {"SUCIDE", SUCIDE_A},
        {"PROG_BLOC_START", PROG_BLOC_START}, {"SCREEN_SHAKE", SCREEN_SHAKE}, {"DUMRETS", DIO_NXT},
        {"ANIBOBJ_B", ANIBOBJ_B}, {"ANIM_CROWD", AC}, {"animate_back", ANIMATE_BACK},
        {"SET_GAME_FLASHES2", fl::SGF2}, {"RANDOM_GAME_FLASHES", fl::RGF}, {"setup_back_anim", fl::SETUP},
        {"FLASH_TYPE_1", fl::FLASH_TYPE_1}, {"FLASH_TYPE_2", fl::FLASH_TYPE_2}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("PROGRESS.ASM (the screen) is not laid out as expected: ") + name;
            return false;
        }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {DMA_IT_OUT, leaf_entry<dio_entry<DMA_IT_OUT>>},       {DIO_DMAOK, leaf_entry<dio_entry<DIO_DMAOK>>},
        {BLAST, leaf_entry<blast_entry<BLAST>>},               {BLAST_NEXT, leaf_entry<blast_entry<BLAST_NEXT>>},
        {IGNORE_BLOCK, leaf_entry<blast_entry<IGNORE_BLOCK>>}, {MOVE_BITS, leaf_entry<move_bits>},
        {DIO_NXT, leaf_entry<dumrets>},
        {ANIBOBJ_B, leaf_entry<anibobj_b>},           {AC, leaf_entry<ac_entry<AC>>},
        {AC_WAKE, leaf_entry<ac_entry<AC_WAKE>>},     {AC_R_ANIM, leaf_entry<ac_entry<AC_R_ANIM>>},
        {AC_R_OBJ, leaf_entry<ac_entry<AC_R_OBJ>>},
        {AC_EXIT, leaf_entry<ac_entry<AC_EXIT>>},             {RGF_DEL, leaf_entry<rgf_del>},
        {RGF_DIE, leaf_entry<rgf_die>},
        {fl::SGF2, leaf_entry<flash_entry<fl::SGF2>>},       {fl::SGF_END, leaf_entry<flash_entry<fl::SGF_END>>},       {fl::NO_CREATE, leaf_entry<flash_entry<fl::NO_CREATE>>},
        {fl::SGF_WAKE, leaf_entry<flash_entry<fl::SGF_WAKE>>}, {fl::RGF, leaf_entry<flash_entry<fl::RGF>>},
        {fl::R_RND1, leaf_entry<flash_entry<fl::R_RND1>>},   {fl::R_RND2, leaf_entry<flash_entry<fl::R_RND2>>},
        {fl::R_BEGIN, leaf_entry<flash_entry<fl::R_BEGIN>>}, {fl::R_PER, leaf_entry<flash_entry<fl::R_PER>>},
        {fl::R_RND3, leaf_entry<flash_entry<fl::R_RND3>>},   {fl::NO_SOUNDS, leaf_entry<flash_entry<fl::NO_SOUNDS>>},
        {fl::R_SETUP, leaf_entry<flash_entry<fl::R_SETUP>>}, {fl::SETUP, leaf_entry<flash_entry<fl::SETUP>>}, {fl::R_ANIMB, leaf_entry<flash_entry<fl::R_ANIMB>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "progress screen (an entry, a loop block, or #dmaok)")) {
            error = "cannot register native progress screen entries";
            return false;
        }
        for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{pw::L1, leaf_entry<pregame_walk_entry<pw::L1>>},
                                   {pw::L1_R1, leaf_entry<pregame_walk_entry<pw::L1_R1>>},
                                   {pw::L1_R2, leaf_entry<pregame_walk_entry<pw::L1_R2>>},
                                   {pw::L2, leaf_entry<pregame_walk_entry<pw::L2>>},
                                   {pw::L2_R, leaf_entry<pregame_walk_entry<pw::L2_R>>},
                                   {pw::L, leaf_entry<pregame_walk_entry<pw::L>>},
                                   {pw::L_R, leaf_entry<pregame_walk_entry<pw::L_R>>},
                                   {pw::L_NB, leaf_entry<pregame_walk_entry<pw::L_NB>>},
                                   {pw::L_R1, leaf_entry<pregame_walk_entry<pw::L_R1>>},
                                   {pw::L_R2, leaf_entry<pregame_walk_entry<pw::L_R2>>},
                                   {sb::WAIT, leaf_entry<sel_box_entry<sb::WAIT>>},
                                   {sb::NO_CHANGE, leaf_entry<sel_box_entry<sb::NO_CHANGE>>},
                                   {sb::WAKE, leaf_entry<sel_box_entry<sb::WAKE>>},
                                   {sb::R_BUT, leaf_entry<sel_box_entry<sb::R_BUT>>},
                                   {sb::R_STICK, leaf_entry<sel_box_entry<sb::R_STICK>>},
                                   {HILIGHT, leaf_entry<hilight>},
                                   {SET_PCURS_POS, leaf_entry<set_pcurs_pos>},
                                   {qw::SW, leaf_entry<question_entry<qw::SW>>},
                                   {qw::SET_CURS, leaf_entry<question_entry<qw::SET_CURS>>},
                                   {qw::R_SPP, leaf_entry<question_entry<qw::R_SPP>>},
                                   {qw::DO_HI, leaf_entry<question_entry<qw::DO_HI>>},
                                   {qw::R_HI, leaf_entry<question_entry<qw::R_HI>>},
                                   {qw::WAKE, leaf_entry<question_entry<qw::WAKE>>},
                                   {qw::R_B1, leaf_entry<question_entry<qw::R_B1>>},
                                   {qw::R_GP1, leaf_entry<question_entry<qw::R_GP1>>},
                                   {qw::R_S1, leaf_entry<question_entry<qw::R_S1>>},
                                   {qw::CK_P2, leaf_entry<question_entry<qw::CK_P2>>},
                                   {qw::R_B2, leaf_entry<question_entry<qw::R_B2>>},
                                   {qw::R_GP2, leaf_entry<question_entry<qw::R_GP2>>},
                                   {qw::R_S2, leaf_entry<question_entry<qw::R_S2>>},
                                   {qw::P2_DONE, leaf_entry<question_entry<qw::P2_DONE>>},
                                   {0xFF9B84C0u, leaf_entry<flash_pcurs>},
                                   {pcy::START, leaf_entry<palette_cycle_entry<pcy::START>>},
                                   {pcy::LOOP, leaf_entry<palette_cycle_entry<pcy::LOOP>>},
                                   {pcy::R_PAL, leaf_entry<palette_cycle_entry<pcy::R_PAL>>},
                                   {pcy::WAKE, leaf_entry<palette_cycle_entry<pcy::WAKE>>},
                                   {mp::SIF, leaf_entry<sif>},
                                   {mp::SIF_R, leaf_entry<sif_after>},
                                   {mp::SSS, leaf_entry<sss>},
                                   {mp::SSS_R, leaf_entry<sss_after>},
                                   {mp::MP, leaf_entry<progress_scroll_entry<mp::MP>>},
                                   {mp::R_BG, leaf_entry<progress_scroll_entry<mp::R_BG>>},
                                   {mp::R_SIF, leaf_entry<progress_scroll_entry<mp::R_SIF>>},
                                   {mp::R_GAB, leaf_entry<progress_scroll_entry<mp::R_GAB>>},
                                   {mp::R_SSS, leaf_entry<progress_scroll_entry<mp::R_SSS>>},
                                   {mp::WAKE, leaf_entry<progress_scroll_entry<mp::WAKE>>},
                                   {mp::STILL, leaf_entry<progress_scroll_entry<mp::STILL>>},
                                   {mp::SP_WAKE, leaf_entry<progress_scroll_entry<mp::SP_WAKE>>},
                                   {mp::SP_R_SIF, leaf_entry<progress_scroll_entry<mp::SP_R_SIF>>},
                                   {mp::SP_R_GAB, leaf_entry<progress_scroll_entry<mp::SP_R_GAB>>},
                                   {mp::NST, leaf_entry<progress_scroll_entry<mp::NST>>},
                                   {MOVE_BLOC, leaf_entry<move_bloc>},
                                   {SL_OPEN.top, leaf_entry<slide_entry<true, SL_OPEN.top>>},
                                   {SL_OPEN.next, leaf_entry<slide_entry<true, SL_OPEN.next>>},
                                   {SL_OPEN.ret, leaf_entry<slide_entry<true, SL_OPEN.ret>>},
                                   {SL_OPEN.wake, leaf_entry<slide_entry<true, SL_OPEN.wake>>},
                                   {SL_CLOSE.top, leaf_entry<slide_entry<false, SL_CLOSE.top>>},
                                   {SL_CLOSE.next, leaf_entry<slide_entry<false, SL_CLOSE.next>>},
                                   {SL_CLOSE.ret, leaf_entry<slide_entry<false, SL_CLOSE.ret>>},
                                   {SL_CLOSE.wake, leaf_entry<slide_entry<false, SL_CLOSE.wake>>},
                                   {lfp::DOWN, leaf_entry<lfp_entry<lfp::DOWN>>},
                                   {lfp::DOWN_WAKE, leaf_entry<lfp_entry<lfp::DOWN_WAKE>>},
                                   {lfp::UP, leaf_entry<lfp_entry<lfp::UP>>},
                                   {lfp::UP_WAKE, leaf_entry<lfp_entry<lfp::UP_WAKE>>},
                                   {lfp::EXIT, leaf_entry<lfp_entry<lfp::EXIT>>},
                                   {dcf::TOP, leaf_entry<crowd_flash_entry<dcf::TOP>>},
                                   {dcf::R_RND, leaf_entry<crowd_flash_entry<dcf::R_RND>>},
                                   {dcf::WAKE, leaf_entry<crowd_flash_entry<dcf::WAKE>>},
                                   {dcf::R_SETUP, leaf_entry<crowd_flash_entry<dcf::R_SETUP>>},
                                   {dcf::BACK, leaf_entry<crowd_flash_entry<dcf::BACK>>},
                                   {LINES_A, leaf_entry<lines>},
                                   {DISPLAY_LINE, leaf_entry<display_line>},
                                   {0xFF9A93D0u, leaf_entry<display_line_tail>},
                                   {0xFF9A9150u, leaf_entry<lines_resume>},
                                   {DSIF, leaf_entry<dsif_entry<DSIF>>},
                                   {DSIF_R1, leaf_entry<dsif_entry<DSIF_R1>>},
                                   {DSIF_R2, leaf_entry<dsif_entry<DSIF_R2>>},
                                   {EXPAND, leaf_entry<expand_entry<EXPAND>>},
                                   {EXPAND_NM, leaf_entry<expand_entry<EXPAND_NM>>},
                                   {EXPAND_WAKE, leaf_entry<expand_entry<EXPAND_WAKE>>},
                                   {fpc::R_SND, leaf_entry<flash_pcurs_entry<fpc::R_SND>>},
                                   {fpc::LOOP, leaf_entry<flash_pcurs_entry<fpc::LOOP>>},
                                   {fpc::MID, leaf_entry<flash_pcurs_entry<fpc::MID>>},
                                   {fpc::END, leaf_entry<flash_pcurs_entry<fpc::END>>},
                                   {SSS_R_START, leaf_entry<sss_r_start>},
                                   {fl::RF, leaf_entry<flash_entry<fl::RF>>},
                                   {fl::RF_R1, leaf_entry<flash_entry<fl::RF_R1>>},
                                   {fl::RANDOM_2, leaf_entry<flash_entry<fl::RANDOM_2>>},
                                   {DO_FLASH, leaf_entry<do_flash>},
                                   {DO_FLASH_BACK, leaf_entry<do_flash_back>},
                                   {START_THEM, leaf_entry<start_them>},
                                   {START_THEM_R1, leaf_entry<start_them_r1>},
                                   {JASON.start + 0, leaf_entry<crowd_start_entry<JASON, JASON.start + 0>>},
                                   {JASON.start + 0x100, leaf_entry<crowd_start_entry<JASON, JASON.start + 0x100>>},
                                   {JASON.move + 0, leaf_entry<crowd_move_entry<JASON, JASON.move + 0>>},
                                   {JASON.move + 0x50, leaf_entry<crowd_move_entry<JASON, JASON.move + 0x50>>},
                                   {JASON.move + 0x90, leaf_entry<crowd_move_entry<JASON, JASON.move + 0x90>>},
                                   {JASON.move + 0x160, leaf_entry<crowd_move_entry<JASON, JASON.move + 0x160>>},
                                   {JASON.move + 0x1D0, leaf_entry<crowd_move_entry<JASON, JASON.move + 0x1D0>>},
                                   {TONY.start + 0, leaf_entry<crowd_start_entry<TONY, TONY.start + 0>>},
                                   {TONY.start + 0x100, leaf_entry<crowd_start_entry<TONY, TONY.start + 0x100>>},
                                   {TONY.move + 0, leaf_entry<crowd_move_entry<TONY, TONY.move + 0>>},
                                   {TONY.move + 0x50, leaf_entry<crowd_move_entry<TONY, TONY.move + 0x50>>},
                                   {TONY.move + 0x90, leaf_entry<crowd_move_entry<TONY, TONY.move + 0x90>>},
                                   {TONY.move + 0x160, leaf_entry<crowd_move_entry<TONY, TONY.move + 0x160>>},
                                   {TONY.move + 0x1D0, leaf_entry<crowd_move_entry<TONY, TONY.move + 0x1D0>>},
                                   {VOGEL.start + 0, leaf_entry<crowd_start_entry<VOGEL, VOGEL.start + 0>>},
                                   {VOGEL.start + 0x100, leaf_entry<crowd_start_entry<VOGEL, VOGEL.start + 0x100>>},
                                   {VOGEL.move + 0, leaf_entry<crowd_move_entry<VOGEL, VOGEL.move + 0>>},
                                   {VOGEL.move + 0x50, leaf_entry<crowd_move_entry<VOGEL, VOGEL.move + 0x50>>},
                                   {VOGEL.move + 0x90, leaf_entry<crowd_move_entry<VOGEL, VOGEL.move + 0x90>>},
                                   {VOGEL.move + 0x160, leaf_entry<crowd_move_entry<VOGEL, VOGEL.move + 0x160>>},
                                   {VOGEL.move + 0x1D0, leaf_entry<crowd_move_entry<VOGEL, VOGEL.move + 0x1D0>>},
                                   {mo::LOOP, leaf_entry<move_on_entry<mo::LOOP>>},
                                   {mo::R_BG, leaf_entry<move_on_entry<mo::R_BG>>},
                                   {mo::WAKE, leaf_entry<move_on_entry<mo::WAKE>>},
                                   {mo::DONE, leaf_entry<move_on_entry<mo::DONE>>},
                                   {mo::D_R_BG, leaf_entry<move_on_entry<mo::D_R_BG>>},
                                   {mo::D_WAKE, leaf_entry<move_on_entry<mo::D_WAKE>>},
                                   {fi::TOP, leaf_entry<flash_it_entry<fi::TOP>>},
                                   {fi::LOOP, leaf_entry<flash_it_entry<fi::LOOP>>},
                                   {fi::MID, leaf_entry<flash_it_entry<fi::MID>>},
                                   {fi::END, leaf_entry<flash_it_entry<fi::END>>},
                                   {shk::TOP, leaf_entry<shake_entry<shk::TOP>>},
                                   {shk::LOOP, leaf_entry<shake_entry<shk::LOOP>>},
                                   {shk::WAKE, leaf_entry<shake_entry<shk::WAKE>>},
                                   {MOVE_LINE, leaf_entry<expand_entry<MOVE_LINE>>},
                                   {0xFF9A88C0u, leaf_entry<set_initial_lines>},
                                   {sl::OPEN, leaf_entry<screen_line_entry<sl::OPEN>>},
                                   {sl::O_R_PAL, leaf_entry<screen_line_entry<sl::O_R_PAL>>},
                                   {sl::O_R_INIT, leaf_entry<screen_line_entry<sl::O_R_INIT>>},
                                   {sl::CLOSE, leaf_entry<screen_line_entry<sl::CLOSE>>},
                                   {sl::C_R_BUT, leaf_entry<screen_line_entry<sl::C_R_BUT>>},
                                   {sl::C_R_PAL, leaf_entry<screen_line_entry<sl::C_R_PAL>>},
                                   {sl::C_R_INIT, leaf_entry<screen_line_entry<sl::C_R_INIT>>},
                                   {sl::R_SND1, leaf_entry<screen_line_entry<sl::R_SND1>>},
                                   {sl::R_GP1, leaf_entry<screen_line_entry<sl::R_GP1>>},
                                   {sl::WAKE1, leaf_entry<screen_line_entry<sl::WAKE1>>},
                                   {sl::R_SND2, leaf_entry<screen_line_entry<sl::R_SND2>>},
                                   {sl::R_GP2, leaf_entry<screen_line_entry<sl::R_GP2>>},
                                   {sl::WAKE2, leaf_entry<screen_line_entry<sl::WAKE2>>},
                                   {sl::EXIT_WAKE, leaf_entry<screen_line_entry<sl::EXIT_WAKE>>},
                                   {sl::R_CLEAN, leaf_entry<screen_line_entry<sl::R_CLEAN>>}})
        if (!gsp_native_register(addr, 1, fn, "get ready screen: a wrestler loop")) {
            error = "cannot register native get ready wrestler loops";
            return false;
        }
    return true;
}

}  // namespace wwf::native
