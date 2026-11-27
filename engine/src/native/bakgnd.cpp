// BAKGND.ASM: the main background's display list, kept up with the scroll (BGND_UD1 every tick):
//  - bgnd_delnonvis: blocks (objects on BAKLST) out of the window (the screen plus DISP_PAD) go back to the free list,
//    their bit in BAKBITS cleared;
//  - bgnd_scanmod: for each module of BAKMODS in the window, bgnd_addmod;
//  - bgnd_addmod: the module's blocks (sorted by x; bgnd_get1stx finds the first by a binary search) in the window and
//    not on the list yet get an object (bgnd_addblk: in the original, with native continuations at its returns).
#include "native/native.h"
#include "game/palette.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t BGND_UD1 = 0xFF819F80u, UD1_AFTER_SCAN = 0xFF81A180u, GET1STX = 0xFF819CC0u,
                   SCANMOD = 0xFF81A1B0u, SCAN_AFTER_ADDMOD = 0xFF81A380u, ADDMOD = 0xFF81A3E0u,
                   ADDMOD_AFTER_ADD1 = 0xFF81A730u, ADDMOD_AFTER_ADD2 = 0xFF81A940u, ADDBLK = 0xFF81A980u,
                   DELNONVIS = 0xFF81BA40u;
constexpr uint32_t WORLDTL = 0x01000170u, SCRNTL = 0x01000190u, SCRNLR = 0x010001B0u, BAKLST = 0x010000A0u,
                   BAKMODS = 0x010F2110u, BAKBITS = 0x010EFA00u, OFREE = 0x01000080u;
constexpr uint32_t DISP_PAD = 0x00200040u, WIDEST_BLOCK = 0xFA, BLOCK_SIZE = 0x40;
constexpr uint32_t MAP_X = 0x10, MAP_Y = 0x20, MAP_HDR = 0x30, MAP_H = 0x10, OXPOS = 0x90, OYPOS = 0xB0,
                   OIMG = 0x170, OPLINK = 0x1A0;

Probe p_ud1("BGND_UD1"), p_del("bgnd_delnonvis: a block off the window: freed"),
    p_scan_in("bgnd_scanmod: a module in the window"), p_scan_out("bgnd_scanmod: a module out of the window"),
    p_1st_none("bgnd_get1stx: none"), p_1st_bin("bgnd_get1stx: a binary search step"),
    p_add_slow("bgnd_addmod: a block left of the window's left (slow check)"),
    p_add_fast("bgnd_addmod: a block (quick scan)"), p_add_on("bgnd_addmod: already on the list"),
    p_add_new("bgnd_addmod: a block in the window: add"), p_add_full("bgnd_addmod: no free object"),
    p_add_end("bgnd_addmod: right of the window: done");

// CMPXY Rs,Rd: the flags of Rd - Rs per half (X sign in V, Y sign in C).
inline void cmpxy(gsp_t *c, uint32_t rd, uint32_t rs)
{
    gsp_subxy(c, rd, rs);
}

// a3 = window top left, a4 = bottom right, a8 = BAKLST.
bool bgnd_delnonvis(gsp_t *c, Blocks &blk)
{
    bool first = true;
    for (;;) {
        if (first) {
            LEAF_BLK(DELNONVIS, 3);                                 // #lp
            c->r[A9] = mov(c, c->r[A8]);
            c->r[A8] = mov_ld(c, c->r[A8], 1);
            if (c->z) break;
        }
        first = true;
        LEAF_BLK(0xFF81BA70u, 3);                                   // #lp2
        c->r[A7] = mov_ld(c, c->r[A8] + OXPOS, 0);
        cmpxy(c, c->r[A4], c->r[A7]);
        if (!c->v) {
            LEAF_BLK(0xFF81BAB0u, 4);
            c->r[A0] = mov_ld(c, c->r[A8] + OYPOS, 0);
            c->r[A0] = gsp_sll(c, c->r[A0], 16);
            cmpxy(c, c->r[A4], c->r[A0]);
            if (!c->c) {
                LEAF_BLK(0xFF81BB00u, 5);
                c->r[A1] = mov_ld(c, c->r[A8] + OIMG, 1);
                c->r[A6] = mov_ld(c, c->r[A1], 0);
                c->r[A7] = gsp_add(c, c->r[A7], c->r[A6], 0);
                cmpxy(c, c->r[A7], c->r[A3]);
                if (!c->v) {
                    LEAF_BLK(0xFF81BB60u, 5);
                    c->r[A7] = mov_ld(c, c->r[A1] + MAP_H, 0);
                    c->r[A7] = gsp_sll(c, c->r[A7], 16);
                    c->r[A0] = gsp_add(c, c->r[A0], c->r[A7], 0);
                    cmpxy(c, c->r[A0], c->r[A3]);
                    if (!c->c) continue;                            // in the window: the next
                }
            }
        }
        hit(p_del);
        LEAF_BLK(0xFF81BBC0u, 11);                                  // DEL_IT
        c->r[A0] = mov_ld(c, c->r[A8] + OPLINK, 1);
        c->r[A7] = mov(c, gsp_sext(gsp_rd(c, c->r[A0], 8), 8));
        c->r[A7] = gsp_sll(c, c->r[A7], 25);
        c->r[A7] = gsp_srl(c, c->r[A7], 25);
        gsp_wr(c, c->r[A0], 8, c->r[A7]);
        gsp_st(c, c->r[A9], 1, gsp_ld(c, c->r[A8], 1));             // unlink
        c->r[A0] = mov_ld(c, OFREE, 1);
        gsp_st(c, c->r[A8], 1, c->r[A0]);
        gsp_st(c, OFREE, 1, c->r[A8]);
        c->r[A8] = mov_ld(c, c->r[A9], 1);
        if (c->z) break;
        first = false;                                              // jrnz #lp2
    }
    LEAF_BLK(0xFF81BCC0u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

// a0 = an x, a1 = the block table, a2 = its end -> a0 = the first block with x >= a0 (Z: none).
bool bgnd_get1stx(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(GET1STX, 6);
    push_regs(c, {A1, A2, A8, A9, A10});
    c->r[A9] = 0;
    c->z = 1;
    c->r[A2] = gsp_sub(c, c->r[A2], c->r[A1], 0);
    c->r[A2] = gsp_srl(c, c->r[A2], 6);
    c->r[A1] = gsp_add(c, c->r[A1], MAP_X, 0);
    c->r[A14] = 5;                                                  // movk
    for (;;) {
        LEAF_BLK(0xFF819D40u, 4);                                   // #lp: binary search down to 5
        c->r[A10] = mov(c, c->r[A2]);
        c->r[A10] = gsp_sub(c, c->r[A10], c->r[A9], 0);
        gsp_sub(c, c->r[A10], c->r[A14], 0);
        if (is_le(c)) break;
        hit(p_1st_bin);
        LEAF_BLK(0xFF819D80u, 8);
        c->r[A10] = gsp_srl(c, c->r[A10], 1);
        c->r[A10] = gsp_add(c, c->r[A10], c->r[A9], 0);
        c->r[A8] = mov(c, c->r[A10]);
        c->r[A8] = gsp_sll(c, c->r[A8], 6);
        c->r[A8] = gsp_add(c, c->r[A8], c->r[A1], 0);
        c->r[A8] = mov_ld(c, c->r[A8], 0);
        gsp_sub(c, c->r[A8], c->r[A0], 0);
        if (is_lt(c)) {
            LEAF_BLK(0xFF819E20u, 2);                               // blow
            c->r[A9] = mov(c, c->r[A10]);
        } else {
            LEAF_BLK(0xFF819E00u, 2);
            c->r[A2] = mov(c, c->r[A10]);
        }
    }
    LEAF_BLK(0xFF819E40u, 5);                                       // lsrch: linear from low to high
    c->r[A9] = gsp_sll(c, c->r[A9], 6);
    c->r[A2] = gsp_sll(c, c->r[A2], 6);
    c->r[A9] = gsp_add(c, c->r[A9], c->r[A1], 0);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A1], 0);
    c->r[A8] = mov(c, BLOCK_SIZE);
    for (;;) {
        LEAF_BLK(0xFF819EA0u, 3);                                   // #linlp
        c->r[A10] = mov_ld(c, c->r[A9], 0);
        gsp_sub(c, c->r[A10], c->r[A0], 0);
        if (is_ge(c)) {
            LEAF_BLK(0xFF819F20u, 2);                               // GOTB
            c->r[A0] = mov(c, c->r[A9]);
            c->r[A0] = gsp_sub(c, c->r[A0], MAP_X, 0);
            break;
        }
        LEAF_BLK(0xFF819ED0u, 3);
        c->r[A9] = gsp_add(c, c->r[A9], c->r[A8], 0);
        gsp_sub(c, c->r[A9], c->r[A2], 0);
        if (is_le(c)) continue;
        hit(p_1st_none);
        LEAF_BLK(0xFF819F00u, 2);
        c->r[A0] = 0;
        c->z = 1;
        break;
    }
    LEAF_BLK(0xFF819F50u, 2);                                       // #x
    pop_regs(c, {A10, A9, A8, A2, A1});
    leaf_rets(c);
    return true;
}

// bgnd_addmod from `at` (its entry or the returns of callr bgnd_addblk).
// a1 = block table, a2 = its end, a3 / a4 = window (module relative), a5 = headers, a7 = BAKBITS of the module,
// a9 = module position, a10 = palettes.
bool bgnd_addmod_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case ADDMOD: break;
    case ADDMOD_AFTER_ADD1:
        LEAF_BLK(ADDMOD_AFTER_ADD1, 1);
        if (!c->c) goto sclp1;
        hit(p_add_full);
        LEAF_BLK(0xFF81A740u, 1);
        goto x;
    case ADDMOD_AFTER_ADD2:
        LEAF_BLK(ADDMOD_AFTER_ADD2, 1);
        if (!c->c) goto sclp2;
        hit(p_add_full);
        goto x;
    default: return false;
    }
    LEAF_BLK(ADDMOD, 5);
    push_regs(c, {A0, A6, A7});
    c->r[A0] = (c->r[A0] & 0xFFFF0000u) | (c->r[A3] & 0xFFFFu);     // movx a3,a0
    c->r[A0] = mov(c, gsp_sext(c->r[A0], c->fs[0]));                // sext
    c->r[A0] = gsp_sub(c, c->r[A0], WIDEST_BLOCK, 0);
    if (!call_leaf(c, 0xFF81A460u, bgnd_get1stx)) return false;
    LEAF_BLK(0xFF81A460u, 1);
    if (c->z) goto x;
    LEAF_BLK(0xFF81A470u, 8);
    c->r[A6] = mov(c, BLOCK_SIZE);
    c->r[A8] = mov(c, c->r[A0]);
    c->r[A8] = gsp_sub(c, c->r[A8], c->r[A1], 0);
    c->r[A8] = gsp_srl(c, c->r[A8], 6);
    c->r[A8] = gsp_add(c, c->r[A8], c->r[A7], 0);
    c->r[A8] = gsp_sub(c, c->r[A8], 8, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A6], 0);
    c->r[A7] = mov(c, c->r[A0]);
sclp1:
    for (;;) {                                                      // #sclp1
        LEAF_BLK(0xFF81A500u, 4);
        c->r[A8] = gsp_add(c, c->r[A8], 1, 0);
        c->r[A7] = gsp_add(c, c->r[A7], c->r[A6], 0);
        gsp_sub(c, c->r[A7], c->r[A2], 0);
        if (is_ge(c)) goto x;
        LEAF_BLK(0xFF81A540u, 2);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));     // movb: the bakbit
        if (c->n) {
            hit(p_add_on);
            continue;
        }
        LEAF_BLK(0xFF81A560u, 3);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_X, 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (!c->v) goto qscanstrt;                                  // x >= left: the quicker scan
        hit(p_add_slow);
        LEAF_BLK(0xFF81A5A0u, 11);
        c->r[A14] = mov_ld(c, c->r[A7] + MAP_HDR, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 20);
        c->r[A14] = gsp_srl(c, c->r[A14], 16);
        c->r[A0] = mov(c, c->r[A14]);
        c->r[A0] = gsp_sll(c, c->r[A0], 2);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A0], 0);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A5], 0);
        c->r[A0] = mov_ld(c, c->r[A14], 0);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->v) continue;                                         // x + w < left
        LEAF_BLK(0xFF81A660u, 4);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_Y, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->c) continue;                                        // y >= bottom
        LEAF_BLK(0xFF81A6B0u, 5);
        c->r[A0] = mov_ld(c, c->r[A14] + MAP_H, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->c) continue;                                         // y + h < top
        hit(p_add_new);
        LEAF_BLK(0xFF81A710u, 1);
        call_original(c, ADDBLK, ADDMOD_AFTER_ADD1);                // callr bgnd_addblk
        return false;
    }
sclp2:
    for (;;) {                                                      // #sclp2
        LEAF_BLK(0xFF81A750u, 4);
        c->r[A8] = gsp_add(c, c->r[A8], 1, 0);
        c->r[A7] = gsp_add(c, c->r[A7], c->r[A6], 0);
        gsp_sub(c, c->r[A7], c->r[A2], 0);
        if (is_ge(c)) goto x;
        LEAF_BLK(0xFF81A790u, 2);
        c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));
        if (c->n) {
            hit(p_add_on);
            continue;
        }
    qscanstrt:
        hit(p_add_fast);
        LEAF_BLK(0xFF81A7B0u, 4);                                   // #qscanstrt
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_Y, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 16);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->c) continue;
        LEAF_BLK(0xFF81A800u, 12);
        c->r[A14] = mov_ld(c, c->r[A7] + MAP_HDR, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 20);
        c->r[A14] = gsp_srl(c, c->r[A14], 16);
        c->r[A0] = mov(c, c->r[A14]);
        c->r[A0] = gsp_sll(c, c->r[A0], 2);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A0], 0);
        c->r[A14] = gsp_add(c, c->r[A14], c->r[A5], 0);
        c->r[A0] = mov_ld(c, c->r[A14] + MAP_H, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 16);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
        cmpxy(c, c->r[A1], c->r[A3]);
        if (c->c) continue;
        LEAF_BLK(0xFF81A8E0u, 3);
        c->r[A1] = mov_ld(c, c->r[A7] + MAP_X, 0);
        cmpxy(c, c->r[A1], c->r[A4]);
        if (!c->v) {
            hit(p_add_end);
            goto x;
        }
        hit(p_add_new);
        LEAF_BLK(0xFF81A920u, 1);
        call_original(c, ADDBLK, ADDMOD_AFTER_ADD2);                // callr bgnd_addblk
        return false;
    }
x:
    LEAF_BLK(0xFF81A950u, 2);                                       // #x
    pop_regs(c, {A7, A6, A0});
    leaf_rets(c);
    return true;
}

// bgnd_scanmod from `at` (its entry or the return of callr bgnd_addmod). a0 = module list, a3 / a4 = window,
// a7 = BAKBITS, a8 = the first module.
bool bgnd_scanmod_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == SCAN_AFTER_ADDMOD) goto after_addmod;
    LEAF_BLK(SCANMOD, 2);
    c->r[A6] = mov(c, c->r[A7]);
    goto next;
    for (;;) {
        LEAF_BLK(0xFF81A240u, 7);                                   // #lp
        c->r[A9] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        c->r[A11] = mov_ld(c, c->r[A8], 1);
        c->r[A8] += c->fs[1];
        c->r[A11] = gsp_addxy(c, c->r[A11], c->r[A9]);
        c->r[A2] = mov_ld(c, c->r[A8], 0);
        c->r[A8] += c->fs[0];
        c->r[A6] = gsp_add(c, c->r[A6], c->r[A2], 0);
        cmpxy(c, c->r[A11], c->r[A3]);
        if (!c->v) {
            LEAF_BLK(0xFF81A2B0u, 1);
            if (!c->c) {
                LEAF_BLK(0xFF81A2C0u, 2);
                cmpxy(c, c->r[A4], c->r[A9]);
                if (!c->v) {
                    LEAF_BLK(0xFF81A2E0u, 1);
                    if (!c->c) {
                        hit(p_scan_in);
                        LEAF_BLK(0xFF81A2F0u, 8);
                        c->r[A2] = gsp_sll(c, c->r[A2], 6);
                        c->r[A1] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A1], 0);
                        c->r[A5] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A10] = mov_ld(c, c->r[A8], 1);
                        c->r[A8] += c->fs[1];
                        c->r[A3] = gsp_subxy(c, c->r[A3], c->r[A9]);
                        c->r[A4] = gsp_subxy(c, c->r[A4], c->r[A9]);
                        gsp_push(c, SCAN_AFTER_ADDMOD);             // callr bgnd_addmod
                        if (!bgnd_addmod_at(c, blk, ADDMOD)) return false;
                    after_addmod:
                        LEAF_BLK(SCAN_AFTER_ADDMOD, 2);
                        c->r[A3] = gsp_addxy(c, c->r[A3], c->r[A9]);
                        c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A9]);
                        goto next;
                    }
                }
            }
        }
        hit(p_scan_out);
    next:
        LEAF_BLK(0xFF81A3A0u, 3);                                   // #next
        c->r[A7] = mov(c, c->r[A6]);
        c->r[A8] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        if (c->z) break;
    }
    LEAF_BLK(0xFF81A3D0u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

// BGND_UD1 from `at` (its entry or the return of callr bgnd_scanmod).
bool bgnd_ud1_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == UD1_AFTER_SCAN) goto after_scan;
    hit(p_ud1);
    LEAF_BLK(BGND_UD1, 12);
    push_regs(c, {A2, A3, A4, A5, A6, A7, A8, A9, A10, A11});
    c->r[A3] = mov_ld(c, WORLDTL, 1);
    c->r[A4] = mov(c, c->r[A3]);
    c->r[A0] = mov_ld(c, SCRNTL, 1);
    c->r[A3] = gsp_addxy(c, c->r[A3], c->r[A0]);
    c->r[A0] = mov_ld(c, SCRNLR, 1);
    c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A0]);
    c->r[A0] = mov(c, DISP_PAD);
    c->r[A3] = gsp_subxy(c, c->r[A3], c->r[A0]);
    c->r[A4] = gsp_addxy(c, c->r[A4], c->r[A0]);
    c->r[A8] = mov(c, BAKLST);
    if (!call_leaf(c, 0xFF81A100u, bgnd_delnonvis)) return false;
    LEAF_BLK(0xFF81A100u, 3);
    c->r[A0] = mov_ld(c, BAKMODS, 1);
    c->r[A7] = mov(c, BAKBITS);
    gsp_push(c, UD1_AFTER_SCAN);                                    // callr bgnd_scanmod
    if (!bgnd_scanmod_at(c, blk, SCANMOD)) return false;
after_scan:
    LEAF_BLK(UD1_AFTER_SCAN, 2);
    pop_regs(c, {A11, A10, A9, A8, A7, A6, A5, A4, A3, A2});
    leaf_rets(c);
    return true;
}

// bgnd_addblk: block a7 of a module (a5 headers, a9 position, a10 palettes) gets an object (GETOBJ; none: the
// original's #x), its bakbit a8 set, position / z / palette (pal_getf) / image / control from the map; z 80..99:
// a routine of z_t (the original's, a native continuation after it); z 100+: a fixed z from #ztbl; then INSOBJ
// (special z) or INSBOBJ. C clear.
constexpr uint32_t AB_R_GETOBJ = 0xFF81A9D0u, AB_R_PAL = 0xFF81AD90u, AB_R_ZT = 0xFF81B060u, AB_R_INSOBJ = 0xFF81B1F0u,
                   AB_R_INSB = 0xFF81B260u, AB_X = 0xFF81B2A0u, GETOBJ_A = 0xFF803200u, PAL_GETF_A = 0xFF815100u,
                   INSOBJ_A = 0xFF803470u, INSBOBJ_A = 0xFF803430u, Z_T = 0xFF81B430u, ZTBL = 0xFF81B2E0u;
Probe p_ab("bgnd_addblk"), p_ab_special("bgnd_addblk: a special z"), p_ab_none("bgnd_addblk: no object (the original)");
bool addblk_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case ADDBLK: break;
    case AB_R_GETOBJ: goto r_getobj;
    case AB_R_PAL: goto r_pal;
    case AB_R_ZT: goto r_zt;
    case AB_R_INSOBJ: goto r_insobj;
    case AB_R_INSB: goto r_insb;
    default: return false;
    }
    hit(p_ab);
    LEAF_BLK(ADDBLK, 2);
    push_regs(c, {A0, A2, A3, A4});
    call_original(c, GETOBJ_A, AB_R_GETOBJ);
    return false;
r_getobj:
    LEAF_BLK(AB_R_GETOBJ, 1);
    if (c->z) {
        hit(p_ab_none);
        continue_original(c, AB_X);
        return false;
    }
    LEAF_BLK(0xFF81A9F0u, 41);
    c->r[A14] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));        // the bakbit
    c->r[A14] |= 0x80;
    c->z = c->r[A14] == 0;
    gsp_wr(c, c->r[A8], 8, c->r[A14]);
    gsp_st(c, c->r[A0] + OPLINK, 1, c->r[A8]);
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, c->r[A0] + 0x190, 0, c->r[A1]);                       // OID
    gsp_st(c, c->r[A0] + 0xE0, 0, c->r[A1]);                        // OFLAGS
    gsp_st(c, c->r[A0] + 0x20, 1, c->r[A1]);                        // OXVEL
    gsp_st(c, c->r[A0] + 0x40, 1, c->r[A1]);                        // OYVEL
    c->r[A1] = mov(c, 0x01000100u);
    gsp_st(c, c->r[A0] + 0x240, 1, c->r[A1]);                       // OSCALE
    c->r[A1] = mov_ld(c, c->r[A7] + MAP_X, 1);
    c->r[A1] = gsp_addxy(c, c->r[A1], c->r[A9]);
    gsp_st(c, c->r[A0] + OXPOS, 0, c->r[A1]);
    c->r[A1] = gsp_srl(c, c->r[A1], 16);
    gsp_st(c, c->r[A0] + OYPOS, 0, c->r[A1]);
    c->r[A4] = mov_ld(c, c->r[A7], 0);                              // map_z,8: map_flags,4: map_pal,4
    c->r[A3] = mov(c, c->r[A4]);
    c->r[A3] = gsp_zext(c->r[A3], c->fs[0]);
    c->z = c->r[A3] == 0;
    c->r[A3] = gsp_srl(c, c->r[A3], 8);
    gsp_st(c, c->r[A0] + 0xD0, 0, c->r[A3]);                        // OZPOS
    c->r[A1] = mov_ld(c, c->r[A7] + MAP_HDR, 0);
    c->r[A14] = (c->r[A14] & 0xFFFF0000u) | (c->r[A1] & 0xFFFFu);   // movx
    c->r[A14] = gsp_sll(c, c->r[A14], 16);
    c->r[A14] = gsp_srl(c, c->r[A14], 28);
    c->r[A14] = gsp_sll(c, c->r[A14], 9);
    c->r[A1] = gsp_sll(c, c->r[A1], 20);
    c->r[A1] = gsp_srl(c, c->r[A1], 16);
    c->r[A3] = mov(c, c->r[A1]);
    c->r[A1] = gsp_sll(c, c->r[A1], 2);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A3], 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A5], 0);                   // the image header
    c->r[A3] = mov(c, c->r[A4]);
    c->r[A4] = gsp_sll(c, c->r[A4], 28);
    c->r[A4] = gsp_srl(c, c->r[A4], 23);
    c->r[A4] = gsp_add(c, c->r[A4], c->r[A14], 0);
    c->r[A4] = gsp_add(c, c->r[A4], c->r[A10], 0);
    c->r[A2] = mov(c, c->r[A0]);
    c->r[A0] = mov_ld(c, c->r[A4], 1);                              // the palette
    c->r[A4] = mov(c, c->r[A1]);
    if (!game::call_cpp<game::get_foreground_palette>(c)) return false;
r_pal:
    LEAF_BLK(AB_R_PAL, 1);
    if (c->z) {
        LEAF_BLK(0xFF81ADA0u, 1);
        c->r[A0] = 0;
        c->z = 1;
    }
    LEAF_BLK(0xFF81ADB0u, 10);                                      // bsetpal
    c->r[A0] = gsp_zext(c->r[A0], c->fs[0]);
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A2] + 0x150, 1, c->r[A0]);                       // OPAL
    c->r[A0] = mov(c, c->r[A2]);
    c->r[A1] = mov(c, c->r[A4]);
    gsp_st(c, c->r[A0] + OIMG, 1, c->r[A1]);
    c->r[A4] = mov_ld(c, c->r[A1] + 0x40, 0);                       // MAP_CTRL
    c->r[A4] |= 0x8002;
    c->z = c->r[A4] == 0;
    c->r[A3] = gsp_srl(c, c->r[A3], 4);
    c->r[A3] = gsp_sll(c, c->r[A3], 30);
    if (!c->c) {
        LEAF_BLK(0xFF81AEA0u, 1);
        c->r[A4] = gsp_add(c, c->r[A4], 1, 0);
    }
    LEAF_BLK(0xFF81AEB0u, 11);                                      // #trans
    c->r[A3] = gsp_srl(c, c->r[A3], 26);
    c->r[A4] |= c->r[A3];
    c->z = c->r[A4] == 0;
    c->r[A2] = mov_ld(c, c->r[A1], 1);                              // ISIZE
    c->r[A1] += c->fs[1];
    c->r[A3] = mov_ld(c, c->r[A1], 1);                              // SAG
    c->r[A4] = gsp_zext(c->r[A4], c->fs[0]);
    c->z = c->r[A4] == 0;
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A1] = gsp_add(c, c->r[A1], 0x150, 0);                      // OSIZE+32
    for (int r : {A2, A3, A4}) {                                    // mmtm a1,a2,a3,a4
        c->r[A1] -= 32;
        gsp_wr(c, c->r[A1], 32, c->r[r]);
    }
    c->r[A4] = mov_ld(c, c->r[A0] + 0xD0, 0);                       // OZPOS
    gsp_sub(c, c->r[A4], 80, 0);
    if (is_lt(c)) {
        LEAF_BLK(0xFF81B230u, 1);                                   // #normz
        call_original(c, INSBOBJ_A, AB_R_INSB);
        return false;
    }
    hit(p_ab_special);
    LEAF_BLK(0xFF81AFA0u, 2);
    gsp_sub(c, c->r[A4], 100, 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF81AFD0u, 6);
        c->r[A14] = mov(c, c->r[A4]);
        c->r[A14] = gsp_sub(c, c->r[A14], 80, 0);
        c->r[A14] = gsp_sll(c, c->r[A14], 5);
        c->r[A14] = gsp_add(c, c->r[A14], Z_T, 0);
        c->r[A14] = mov_ld(c, c->r[A14], 1);
        call_original(c, c->r[A14], AB_R_ZT);                       // call a14
        return false;
    r_zt:
        LEAF_BLK(AB_R_ZT, 1);                                       // jruc #end_clever_stuff
    } else {
        LEAF_BLK(0xFF81B070u, 5);                                   // no_call_routine
        c->r[A4] = gsp_sub(c, c->r[A4], 100, 0);
        c->r[A4] = gsp_sll(c, c->r[A4], 4);
        c->r[A4] = gsp_add(c, c->r[A4], ZTBL, 0);
        c->r[A4] = mov_ld(c, c->r[A4], 0);
        gsp_st(c, c->r[A0] + 0xD0, 0, c->r[A4]);
    }
    LEAF_BLK(0xFF81B100u, 7);                                       // #end_clever_stuff
    c->r[A4] = mov_ld(c, c->r[A0] + 0xE0, 0);
    c->r[A4] |= 0x4000;                                             // M_BOBJ
    c->z = c->r[A4] == 0;
    gsp_st(c, c->r[A0] + 0xE0, 0, c->r[A4]);
    c->r[A4] = 0;
    c->z = 1;
    gsp_st(c, c->r[A0] + 0x20, 1, c->r[A4]);
    gsp_st(c, c->r[A0] + 0x40, 1, c->r[A4]);
    call_original(c, INSOBJ_A, AB_R_INSOBJ);
    return false;
r_insobj:
    LEAF_BLK(AB_R_INSOBJ, 3);
    goto tail;
r_insb:
    LEAF_BLK(AB_R_INSB, 3);
tail:
    c->c = 0;                                                       // clrc
    pop_regs(c, {A4, A3, A2, A0});
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool addblk_entry(gsp_t *c, Blocks &blk)
{
    return addblk_at(c, blk, A);
}

template <uint32_t A>
bool ud1_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_ud1_at(c, blk, A);
}
template <uint32_t A>
bool scanmod_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_scanmod_at(c, blk, A);
}
template <uint32_t A>
bool addmod_entry(gsp_t *c, Blocks &blk)
{
    return bgnd_addmod_at(c, blk, A);
}

}  // namespace

bool register_bakgnd(const SymbolLookup &sym, std::string &error)
{
    game::bind_palette_allocation({sym, error});
    if (!error.empty()) return false;
    const std::pair<const char *, uint32_t> syms[] = {
        {"WORLDTL", WORLDTL}, {"SCRNTL", SCRNTL}, {"SCRNLR", SCRNLR}, {"BAKLST", BAKLST}, {"BAKMODS", BAKMODS},
        {"BAKBITS", BAKBITS}, {"OFREE", OFREE}, {"bgnd_addblk", ADDBLK}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("BAKGND.ASM is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"BGND_UD1", BGND_UD1, leaf_entry<ud1_entry<BGND_UD1>>},
                                      {"bgnd_scanmod", SCANMOD, leaf_entry<scanmod_entry<SCANMOD>>},
                                      {"bgnd_addmod", ADDMOD, leaf_entry<addmod_entry<ADDMOD>>},
                                      {"bgnd_get1stx", GET1STX, leaf_entry<bgnd_get1stx>},
                                      {"bgnd_delnonvis", DELNONVIS, leaf_entry<bgnd_delnonvis>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {UD1_AFTER_SCAN, leaf_entry<ud1_entry<UD1_AFTER_SCAN>>},
        {SCAN_AFTER_ADDMOD, leaf_entry<scanmod_entry<SCAN_AFTER_ADDMOD>>},
        {ADDMOD_AFTER_ADD1, leaf_entry<addmod_entry<ADDMOD_AFTER_ADD1>>},
        {ADDMOD_AFTER_ADD2, leaf_entry<addmod_entry<ADDMOD_AFTER_ADD2>>},
        {ADDBLK, leaf_entry<addblk_entry<ADDBLK>>},
        {AB_R_GETOBJ, leaf_entry<addblk_entry<AB_R_GETOBJ>>},
        {AB_R_PAL, leaf_entry<addblk_entry<AB_R_PAL>>},
        {AB_R_ZT, leaf_entry<addblk_entry<AB_R_ZT>>},
        {AB_R_INSOBJ, leaf_entry<addblk_entry<AB_R_INSOBJ>>},
        {AB_R_INSB, leaf_entry<addblk_entry<AB_R_INSB>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "BAKGND (a return: continued natively)")) {
            error = "cannot register native BAKGND continuations";
            return false;
        }
    return true;
}

}  // namespace wwf::native
