// PAL.ASM pal_getf: the color map of a foreground palette. Natively: the palette is already in color RAM (PALRAM
// holds the pointers of the NUMPAL loaded ones) -> its color map (number * 0x101). A palette not loaded yet
// (a spare slot, pal_clean, pal_set) goes on in the original.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum PsReg { PS_A0 = 0, PS_A1, PS_A2, PS_A3, PS_A14 = 14, PS_B0 = 16, PS_B1 = 17 };
constexpr uint32_t PALTRAM_PS = 0x0105DE20u, NUMPALT_PS = 0x3C;
// PAL.ASM pal_set: a0 = palette, a1 = (slot << 8), a2 = colors -> the first free PALTRAM transfer slot gets them; Z
// (from b0) clear if one was free. a3 kept.
bool pal_set(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF815490u, 3);
    c->r[PS_B1] = mov(c, c->r[PS_A3]);
    c->r[PS_A3] = mov(c, PALTRAM_PS);
    c->r[PS_B0] = mov(c, NUMPALT_PS);
    for (;;) {
        LEAF_BLK(0xFF8154F0u, 2);                                   // #lp
        c->r[PS_A14] = mov_ld(c, c->r[PS_A3], 0);
        c->r[PS_A3] += c->fs[0];
        if (c->z) {
            LEAF_BLK(0xFF815550u, 3);                               // #set
            gsp_st(c, c->r[PS_A3], 1, c->r[PS_A0]);
            c->r[PS_A3] += c->fs[1];
            gsp_st(c, c->r[PS_A3], 0, c->r[PS_A1]);
            gsp_st(c, c->r[PS_A3] - 48, 0, c->r[PS_A2]);
            break;
        }
        LEAF_BLK(0xFF815510u, 2);
        c->r[PS_A3] = gsp_add(c, c->r[PS_A3], 0x30, 0);             // PALTSIZ-16
        if (--c->r[PS_B0] == 0) {
            LEAF_BLK(0xFF815540u, 1);                               // jruc #x
            break;
        }
    }
    LEAF_BLK(0xFF815590u, 3);                                       // #x
    c->r[PS_A3] = mov(c, c->r[PS_B1]);
    c->r[PS_B0] = mov(c, c->r[PS_B0]);
    leaf_rets(c);
    return true;
}

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0, B1 };

constexpr uint32_t PAL_TRANSFER = 0xFF8155C0u, PALTRAM = 0x0105DE20u, NUMPALT = 0x3C, COLRAM = 0x01880000u;
constexpr uint32_t PAL_GETF = 0xFF815100u, LOAD_NEW = 0xFF8151B0u, PALRAM = 0x0105D420u, NUMPAL = 0x50;

Probe p_found("pal_getf: loaded (now)"), p_new("pal_getf: not loaded yet"), p_load("pal_getf: loaded into a spare slot"),
    p_full("pal_getf: no spare slot (pal_clean: the original)");

// a0 = the palette -> a0 = its color map, a1 past its PALRAM slot + 1 (as the original), Z clear. From its entry or
// a block of its search loop (gfp4 / the dsj).
constexpr uint32_t GFP4 = 0xFF815170u, GFP4_DSJ = 0xFF8151A0u;
bool pal_getf_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == GFP4_DSJ) goto dsj;
    if (at == PAL_GETF) {
        LEAF_BLK(PAL_GETF, 4);
        push_l(c, c->r[A2]);
        push_l(c, c->r[A3]);
        c->r[A1] = mov(c, PALRAM);
        c->r[A3] = mov(c, NUMPAL);
    }
    for (;;) {
        LEAF_BLK(GFP4, 3);                                          // gfp4
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        gsp_sub(c, c->r[A2], c->r[A0], 0);
        if (c->z) break;
    dsj:
        LEAF_BLK(GFP4_DSJ, 1);
        if (--c->r[A3] == 0) {                                      // dsj
            hit(p_new);
            goto load_new;
        }
    }
getpn:
    hit(p_found);
    LEAF_BLK(0xFF8153F0u, 9);                                       // getpn
    c->r[A3] = gsp_sub(c, c->r[A3], NUMPAL, 0);
    c->r[A3] = gsp_sub(c, 0, c->r[A3], 0);                          // neg
    c->r[A0] = mov(c, c->r[A3]);
    c->r[A3] = gsp_sll(c, c->r[A3], 8);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A3], 0);
    c->r[A3] = pop_l(c);
    c->r[A2] = pop_l(c);
    c->r[A1] = gsp_add(c, c->r[A1], 1, 0);
    leaf_rets(c);
    return true;
load_new:                                                           // a spare slot in PALFRAM
    LEAF_BLK(LOAD_NEW, 2);
    c->r[A1] = mov(c, PALRAM);                                      // PALFRAM
    c->r[A3] = mov(c, NUMPAL);                                      // NMFPAL
    for (;;) {
        LEAF_BLK(0xFF815200u, 2);                                   // gfp8
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        if (c->z) break;
        LEAF_BLK(0xFF815220u, 1);
        if (--c->r[A3] == 0) {                                      // none: pal_clean and again (the original)
            hit(p_full);
            continue_original(c, 0xFF815230u);
            return false;
        }
    }
    hit(p_load);
    LEAF_BLK(0xFF815310u, 8);                                       // getfp / gbp30
    push_l(c, c->r[A0]);
    push_l(c, c->r[A1]);
    c->r[A1] = mov(c, c->r[A3]);
    c->r[A1] = gsp_sub(c, c->r[A1], NUMPAL, 0);
    c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);                          // neg
    c->r[A1] = gsp_sll(c, c->r[A1], 8);
    c->r[A2] = mov_ld(c, c->r[A0], 0);                              // the palette's color count
    c->r[A0] += c->fs[0];
    if (!call_leaf(c, 0xFF8153B0u, pal_set)) return false;         // callr pal_set: a free PALTRAM transfer slot
    LEAF_BLK(0xFF8153B0u, 2);
    c->r[A1] = gsp_rd(c, c->r[SP], 32);                             // mmfm sp,a0,a1
    c->r[SP] += 32;
    c->r[A0] = gsp_rd(c, c->r[SP], 32);
    c->r[SP] += 32;
    if (c->z) {                                                     // no transfer slot: #err (the original)
        continue_original(c, 0xFF8152D0u);
        return false;
    }
    LEAF_BLK(0xFF8153E0u, 1);
    c->r[A1] -= c->fs[1];
    gsp_st(c, c->r[A1], 1, c->r[A0]);
    goto getpn;
}
bool pal_getf(gsp_t *c, Blocks &blk)
{
    return pal_getf_at(c, blk, PAL_GETF);
}
template <uint32_t A>
bool pal_getf_entry(gsp_t *c, Blocks &blk)
{
    return pal_getf_at(c, blk, A);
}

// pal_clean: every palette slot (but the first) no object (OBJLST, BAKLST) uses is freed - unless IGNORE_SPECIAL and
// IGNORE_THIS_PAL (the original's, with a native continuation) keep it. Every loop block is an entry.
constexpr uint32_t PC_ENTRY = 0xFF814CB0u, PC_LP = 0xFF814D40u, PC_CP20 = 0xFF814D80u, PC_NEXT1 = 0xFF814DC0u,
                   PC_CP30 = 0xFF814DE0u, PC_CP50 = 0xFF814E20u, PC_NEXT2 = 0xFF814E60u, PC_CP60 = 0xFF814E80u,
                   PC_R_IGNORE = 0xFF814F00u, PC_CP70A = 0xFF814F10u, PC_CP80 = 0xFF814F30u, PC_CP90 = 0xFF814F50u,
                   IGNORE_THIS_PAL = 0xFF9AA710u, OBJLST_A = 0x01000060u, BAKLST_A = 0x010000A0u,
                   IGNORE_SPECIAL = 0x011B47F0u;
Probe p_pc("pal_clean"), p_pc_free("pal_clean: a palette freed"), p_pc_ign("pal_clean: IGNORE_THIS_PAL (the original)");
bool pal_clean_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case PC_ENTRY: break;
    case PC_LP: goto lp;
    case PC_CP20: goto cp20;
    case PC_NEXT1: goto next1;
    case PC_CP30: goto cp30;
    case PC_CP50: goto cp50;
    case PC_NEXT2: goto next2;
    case PC_CP60: goto cp60;
    case PC_R_IGNORE: goto r_ignore;
    case PC_CP70A: goto cp70a;
    case PC_CP80: goto cp80;
    case PC_CP90: goto cp90;
    default: return false;
    }
    hit(p_pc);
    LEAF_BLK(PC_ENTRY, 4);
    push_regs(c, {A0, A2, A3, A4});
    c->r[A2] = mov(c, PALRAM + 0x20);                               // PALRAM+PALRSIZ
    c->r[A3] = mov(c, NUMPAL - 1);
    c->r[A4] = mov(c, 0x101);
lp:
    LEAF_BLK(PC_LP, 2);
    c->r[A0] = mov_ld(c, OBJLST_A, 1);
    if (c->z) goto cp30;
cp20:
    LEAF_BLK(PC_CP20, 3);
    c->r[A14] = mov_ld(c, c->r[A0] + 0x150, 0);                     // OPAL
    gsp_sub(c, c->r[A4], c->r[A14], 0);                             // cmp a14,a4
    if (c->z) goto cp80;
next1:
    LEAF_BLK(PC_NEXT1, 2);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    if (!c->z) goto cp20;
cp30:
    LEAF_BLK(PC_CP30, 2);
    c->r[A0] = mov_ld(c, BAKLST_A, 1);
    if (c->z) goto cp60;
cp50:
    LEAF_BLK(PC_CP50, 3);
    c->r[A14] = mov_ld(c, c->r[A0] + 0x150, 0);
    gsp_sub(c, c->r[A4], c->r[A14], 0);                             // cmp a14,a4
    if (c->z) goto cp80;
next2:
    LEAF_BLK(PC_NEXT2, 2);
    c->r[A0] = mov_ld(c, c->r[A0], 1);
    if (!c->z) goto cp50;
cp60:
    LEAF_BLK(PC_CP60, 2);
    c->r[A14] = mov_ld(c, IGNORE_SPECIAL, 0);
    if (c->z) goto cp70a;
    hit(p_pc_ign);
    LEAF_BLK(0xFF814EC0u, 2);
    c->r[A0] = mov_ld(c, c->r[A2], 1);
    call_original(c, IGNORE_THIS_PAL, PC_R_IGNORE);
    return false;
r_ignore:
    LEAF_BLK(PC_R_IGNORE, 1);
    if (c->c) goto cp80;
cp70a:
    hit(p_pc_free);
    LEAF_BLK(PC_CP70A, 2);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A2], 1, c->r[A0]);
cp80:
    LEAF_BLK(PC_CP80, 1);
    c->r[A4] = gsp_add(c, c->r[A4], 0x101, 0);
cp90:
    LEAF_BLK(PC_CP90, 2);
    c->r[A2] = gsp_add(c, c->r[A2], 0x20, 0);                       // PALRSIZ
    if (--c->r[A3] != 0) goto lp;
    LEAF_BLK(0xFF814F80u, 2);
    pop_regs(c, {A4, A3, A2, A0});
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool pal_clean_entry(gsp_t *c, Blocks &blk)
{
    return pal_clean_at(c, blk, A);
}

// pal_transfer (DIRQ, each frame): every queued palette transfer in PALTRAM (count, source, color map) copied into
// color RAM and its slot cleared; the copy is 1 word, 1 long, 2 longs, then 4 longs at a time.
Probe p_pt("pal_transfer: a palette copied");
bool pal_transfer(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(PAL_TRANSFER, 4);
    c->r[A0] = mov(c, PALTRAM);
    c->r[A3] = mov(c, NUMPALT);
    c->r[A6] = 0;
    c->z = 1;
    c->r[A7] = mov(c, COLRAM);
    video::Screen *scr = screen();
    auto copy = [c, scr](int f) {                                   // move *a1+,*a2+[,L]
        const uint32_t t = gsp_ld(c, c->r[A1], f);
        c->r[A1] += c->fs[f];
        const uint32_t a = c->r[A2];
        if (scr && a >= COLRAM && a < COLRAM + 0x80000u && (a & 15) == 0 && (c->fs[f] == 16 || c->fs[f] == 32)) {
            scr->set_color((a - COLRAM) >> 4, static_cast<uint16_t>(t));   // the engine's color RAM
            if (c->fs[f] == 32) scr->set_color(((a - COLRAM) >> 4) + 1, static_cast<uint16_t>(t >> 16));
        } else {
            gsp_st(c, a, f, t);
        }
        c->r[A2] += c->fs[f];
    };
    for (;;) {
        LEAF_BLK(0xFF815650u, 2);                                   // #lp
        c->r[A4] = mov_ld(c, c->r[A0], 0);
        if (c->z) break;
        hit(p_pt);
        LEAF_BLK(0xFF815670u, 9);
        gsp_st(c, c->r[A0], 0, c->r[A6]);
        c->r[A0] += c->fs[0];
        c->r[A1] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        c->r[A2] = mov_ld(c, c->r[A0], 0);
        c->r[A0] += c->fs[0];
        c->r[A2] = gsp_zext(c->r[A2], c->fs[0]);
        c->z = c->r[A2] == 0;
        c->r[A2] = gsp_sll(c, c->r[A2], 4);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A7], 0);
        c->r[A4] = gsp_sll(c, c->r[A4], 23);
        c->r[A4] = gsp_srl(c, c->r[A4], 24);
        if (c->c) {
            LEAF_BLK(0xFF815700u, 1);
            copy(0);
        }
        LEAF_BLK(0xFF815710u, 2);                                   // #1
        c->r[A4] = gsp_srl(c, c->r[A4], 1);
        if (c->c) {
            LEAF_BLK(0xFF815730u, 1);
            copy(1);
        }
        LEAF_BLK(0xFF815740u, 2);                                   // #2
        c->r[A4] = gsp_srl(c, c->r[A4], 1);
        if (c->c) {
            LEAF_BLK(0xFF815760u, 2);
            copy(1);
            copy(1);
        }
        LEAF_BLK(0xFF815780u, 1);                                   // #3
        if (!c->z) {
            do {
                LEAF_BLK(0xFF815790u, 5);                           // #4
                copy(1);
                copy(1);
                copy(1);
                copy(1);
            } while (--c->r[A4] != 0);
        }
        LEAF_BLK(0xFF8157E0u, 1);                                   // #5
        if (--c->r[A3] == 0) break;
    }
    LEAF_BLK(0xFF8157F0u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

// UTIL.ASM __blk45 #loop: a color cycle process (a9 = the current entry of its table, a10 = the table, a11 =
// ticks between steps, PDATA = colors, PDATA+16 = the end mark): while the palette is still the one on the a12
// stack, each step pal_set's this entry, sleeps a11, moves on (wraps at the end mark / a negative entry). The
// palette gone (KILL_US): the original.
namespace cc2 {
constexpr uint32_t LOOP = 0xFF80E540u, SET = 0xFF80E5B0u, R_SET = 0xFF80E620u, WAKE = 0xFF80E660u,
                   CHECK = 0xFF80E690u, RESTUFF = 0xFF80E6D0u, KILL_US = 0xFF80E6F0u, PRCSLP = 0xFF818480u;
}
Probe p_cc2("color cycle: a step");
bool colcyc_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace cc2;
    switch (at) {
    case LOOP: break;
    case SET: goto set;
    case R_SET: goto r_set;
    case WAKE: goto wake;
    case CHECK: goto check;
    case RESTUFF: goto restuff;
    default: return false;
    }
    for (;;) {
        hit(p_cc2);
        LEAF_BLK(LOOP, 7);
        c->r[PS_A14] = mov_ld(c, c->r[12], 1);
        c->r[12] += c->fs[1];
        c->r[PS_A1] = mov_ld(c, c->r[12], 1);
        c->r[12] += c->fs[1];
        c->r[12] -= c->fs[1];
        gsp_st(c, c->r[12], 1, c->r[PS_A1]);
        c->r[12] -= c->fs[1];
        gsp_st(c, c->r[12], 1, c->r[PS_A14]);
        c->r[PS_A0] = mov_ld(c, c->r[PS_A1], 1);
        gsp_sub(c, c->r[PS_A14], c->r[PS_A0], 0);
        if (!c->z) {
            continue_original(c, KILL_US);
            return false;
        }
    set:
        LEAF_BLK(SET, 4);
        c->r[PS_A1] = mov(c, c->r[8]);
        c->r[PS_A0] = mov(c, c->r[9]);
        c->r[PS_A2] = mov_ld(c, c->r[13] + 0x100, 0);               // PDATA
        if (!call_leaf(c, R_SET, pal_set)) return false;
    r_set:
        LEAF_BLK(R_SET, 2);
        c->r[PS_A0] = mov(c, c->r[11]);
        call_original(c, PRCSLP, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 3);
        c->r[9] = gsp_add(c, c->r[9], 0x10, 0);
        c->r[PS_A0] = mov_ld(c, c->r[9], 0);
        if (!c->n) {
        check:
            LEAF_BLK(CHECK, 3);
            c->r[PS_A1] = mov_ld(c, c->r[13] + 0x110, 0);           // PDATA+16
            gsp_sub(c, c->r[PS_A1], c->r[PS_A0], 0);
            if (!c->z) continue;
        }
    restuff:
        LEAF_BLK(RESTUFF, 2);
        c->r[9] = mov(c, c->r[10]);
    }
}
template <uint32_t A>
bool colcyc_entry(gsp_t *c, Blocks &blk) { return colcyc_at(c, blk, A); }

// PAL.ASM fade_up / fade_down / fade_up_half / fade_down_half (a process; a10 = a 0-ended list of palettes left
// alone, or 0; a11 = the step of the full fades, the half fades step 16): the brightness range (fade_start ->
// fade_end, 256 = full) and step, then do_fade: each tick the sky color (IRQSKYE, from its value at the start) and
// every loaded palette (PALRAM, NUMPAL) not in the list, its colors from FADERAM scaled by a10/256, go out as
// transfers (pal_set); a10 steps on until past fade_end, then SUCIDE. Every loop block is an entry (the colors of
// 80 palettes take a long tick: the time slice often ends inside).
namespace fd {
constexpr uint32_t UP = 0xFF8173B0u, DOWN = 0xFF8174C0u, UP_HALF = 0xFF8175C0u, DOWN_HALF = 0xFF8176E0u,
                   DO_FADE = 0xFF817800u, LOOP = 0xFF817890u, NEXT_PAL = 0xFF817A70u, COPY = 0xFF817B50u,
                   R_SET = 0xFF817D20u, DONE = 0xFF817D40u, WAKE = 0xFF817DC0u, FADE_START = 0x0105D3D0u,
                   FADE_END = 0x0105D3E0u, FADE_INC = 0x0105D3F0u, FADE_LIST = 0x0105D400u, IRQSKYE = 0x0105C230u,
                   IRQSKYEO = 0x010AED30u, FADERAM = 0x0105ED20u, PALRAM_F = 0x0105D420u, PRCSLP_F = 0xFF818480u,
                   SUCIDE_F = 0xFF8185E0u;
}
Probe p_fade("do_fade: a tick"), p_fade_pal("do_fade: a palette"), p_fade_skip("do_fade: a palette left alone");
// a11 = a 15-bit color -> a7 = its three 5-bit parts each scaled by a10/256 (a9, a11 used), as the original.
void fade_color(gsp_t *c)
{
    c->r[A7] = 0x1F;                                                // movk
    c->r[A7] &= c->r[A11];
    c->z = c->r[A7] == 0;
    c->r[A11] = gsp_srl(c, c->r[A11], 5);
    c->r[A9] = 0x1F;
    c->r[A9] &= c->r[A11];
    c->z = c->r[A9] == 0;
    c->r[A11] = gsp_srl(c, c->r[A11], 5);
    gsp_mpyu(c, A10, A7);
    c->r[A7] = gsp_srl(c, c->r[A7], 8);
    gsp_mpyu(c, A10, A9);
    c->r[A9] = gsp_srl(c, c->r[A9], 8);
    gsp_mpyu(c, A10, A11);
    c->r[A11] = gsp_srl(c, c->r[A11], 8);
    c->r[A11] = gsp_sll(c, c->r[A11], 10);
    c->r[A7] |= c->r[A11];
    c->z = c->r[A7] == 0;
    c->r[A9] = gsp_sll(c, c->r[A9], 5);
    c->r[A7] |= c->r[A9];
    c->z = c->r[A7] == 0;
}
bool fade_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fd;
    switch (at) {
    case UP:
        LEAF_BLK(UP, 8);
        gsp_st(c, FADE_LIST, 1, c->r[A10]);
        c->r[A0] = 0;                                               // clr
        c->z = 1;
        gsp_st(c, FADE_START, 0, c->r[A0]);
        c->r[A0] = mov(c, 256);
        gsp_st(c, FADE_END, 0, c->r[A0]);
        c->r[A0] = mov(c, c->r[A11]);
        gsp_st(c, FADE_INC, 0, c->r[A0]);
        goto do_fade;
    case DOWN:
        LEAF_BLK(DOWN, 7);
        gsp_st(c, FADE_LIST, 1, c->r[A10]);
        c->r[A0] = mov(c, 256);
        gsp_st(c, FADE_START, 0, c->r[A0]);
        c->r[A0] = 0;
        c->z = 1;
        gsp_st(c, FADE_END, 0, c->r[A0]);
        gsp_st(c, FADE_INC, 0, c->r[A11]);
        goto do_fade;
    case UP_HALF:
    case DOWN_HALF:
        LEAF_BLK(at, 8);
        gsp_st(c, FADE_LIST, 1, c->r[A10]);
        c->r[A0] = mov(c, at == UP_HALF ? 128 : 256);
        gsp_st(c, FADE_START, 0, c->r[A0]);
        c->r[A0] = mov(c, at == UP_HALF ? 256 : 128);
        gsp_st(c, FADE_END, 0, c->r[A0]);
        c->r[A0] = 16;                                              // movk
        gsp_st(c, FADE_INC, 0, c->r[A0]);
        goto do_fade;
    case DO_FADE: goto do_fade;
    case LOOP: goto loop;
    case NEXT_PAL: goto next_pal;
    case COPY: goto copy;
    case R_SET: goto r_set;
    case DONE: goto done;
    case WAKE: goto wake;
    default: return false;
    }
do_fade:
    LEAF_BLK(DO_FADE, 3);
    c->r[A0] = mov_ld(c, IRQSKYE, 0);
    gsp_st(c, IRQSKYEO, 0, c->r[A0]);
    c->r[A10] = mov_ld(c, FADE_START, 0);
    for (;;) {
    loop:
        hit(p_fade);
        LEAF_BLK(LOOP, 21);                                         // #fade_loop
        c->r[A11] = mov_ld(c, IRQSKYEO, 0);
        fade_color(c);
        gsp_st(c, IRQSKYE, 0, c->r[A7]);
        c->r[A4] = mov(c, FADERAM);
        c->r[A1] = mov(c, PALRAM_F);
        c->r[A3] = mov(c, 0x50);                                    // NUMPAL
        do {
        next_pal:
            LEAF_BLK(NEXT_PAL, 2);
            c->r[A2] = mov_ld(c, c->r[A1], 1);
            c->r[A1] += c->fs[1];
            if (c->z) goto done;                                    // #empty_pal
            LEAF_BLK(0xFF817A90u, 2);
            c->r[A7] = mov_ld(c, FADE_LIST, 1);
            if (!c->z) {
                LEAF_BLK(0xFF817AD0u, 1);                           // jruc #start
                for (;;) {
                    LEAF_BLK(0xFF817B00u, 2);                       // #start
                    c->r[A9] = mov_ld(c, c->r[A7], 1);
                    c->r[A7] += c->fs[1];
                    if (c->z) break;
                    LEAF_BLK(0xFF817AE0u, 2);                       // #next_check
                    gsp_sub(c, c->r[A2], c->r[A9], 0);
                    if (c->z) {
                        hit(p_fade_skip);
                        goto done;
                    }
                }
            }
            hit(p_fade_pal);
            LEAF_BLK(0xFF817B20u, 3);                               // #skip_check
            c->r[A5] = mov_ld(c, c->r[A2], 0);
            c->r[A2] += c->fs[0];
            c->r[A8] = mov(c, c->r[A5]);
            c->r[A6] = mov(c, c->r[A4]);
            do {
            copy:
                LEAF_BLK(COPY, 19);                                 // #copy_loop
                c->r[A11] = mov_ld(c, c->r[A2], 0);
                c->r[A2] += c->fs[0];
                fade_color(c);
                gsp_st(c, c->r[A6], 0, c->r[A7]);
                c->r[A6] += c->fs[0];
            } while (--c->r[A8] != 0);                              // dsj a8
            LEAF_BLK(0xFF817C80u, 8);
            push_l(c, c->r[A1]);
            push_l(c, c->r[A2]);
            c->r[A0] = mov(c, c->r[A4]);
            c->r[A1] = mov(c, 0x50);
            c->r[A1] = gsp_sub(c, c->r[A1], c->r[A3], 0);
            c->r[A1] = gsp_sll(c, c->r[A1], 8);
            c->r[A2] = mov(c, c->r[A5]);
            if (!call_leaf(c, R_SET, pal_set)) return false;
        r_set:
            LEAF_BLK(R_SET, 2);
            c->r[A2] = pop_l(c);
            c->r[A1] = pop_l(c);
        done:
            LEAF_BLK(DONE, 2);                                      // #done / #empty_pal
            c->r[A4] = gsp_add(c, c->r[A4], 0x1000, 0);             // FPALSZ
        } while (--c->r[A3] != 0);                                  // dsj a3,#next_pal
        LEAF_BLK(0xFF817D80u, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_F, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 4);
        c->r[A0] = mov_ld(c, FADE_START, 0);
        c->r[A1] = mov_ld(c, FADE_END, 0);
        gsp_sub(c, c->r[A1], c->r[A0], 0);
        if (!c->c && !c->z) {                                       // jrhi #fading_up
            LEAF_BLK(0xFF817ED0u, 4);
            c->r[A0] = mov_ld(c, FADE_INC, 0);
            c->r[A10] = gsp_add(c, c->r[A10], c->r[A0], 0);
            gsp_sub(c, c->r[A10], c->r[A1], 0);
            if (c->c || c->z) continue;                             // jrls #fade_loop
            LEAF_BLK(0xFF817F30u, 1);
            break;
        }
        LEAF_BLK(0xFF817E40u, 4);
        c->r[A0] = mov_ld(c, FADE_INC, 0);
        c->r[A10] = gsp_sub(c, c->r[A10], c->r[A0], 0);
        gsp_sub(c, c->r[A10], c->r[A1], 0);
        if (!(c->n ^ c->v)) continue;                               // jrge #fade_loop
        LEAF_BLK(0xFF817EA0u, 1);
        break;
    }
    c->pc = SUCIDE_F;
    return false;
}
template <uint32_t A>
bool fade_entry(gsp_t *c, Blocks &blk) { return fade_at(c, blk, A); }

}  // namespace

bool pal_transfer_leaf(gsp_t *c, Blocks &blk)
{
    return pal_transfer(c, blk);
}

bool pal_getf_leaf(gsp_t *c, Blocks &blk)
{
    return pal_getf(c, blk);
}

bool register_pal(const SymbolLookup &sym, std::string &error)
{
    if (sym("PALRAM") != PALRAM || sym("getpn") != 0xFF8153F0u) {
        error = "PAL.ASM is not laid out as expected (pal_getf)";
        return false;
    }
    if (sym("PALTRAM") != PALTRAM) {
        error = "PAL.ASM is not laid out as expected (pal_transfer)";
        return false;
    }
    if (sym("pal_clean") != PC_ENTRY || sym("IGNORE_THIS_PAL") != IGNORE_THIS_PAL || sym("gfp4") != GFP4) {
        error = "PAL.ASM is not laid out as expected (pal_clean / gfp4)";
        return false;
    }
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{cc2::LOOP, leaf_entry<colcyc_entry<cc2::LOOP>>},
                                   {cc2::SET, leaf_entry<colcyc_entry<cc2::SET>>},
                                   {cc2::R_SET, leaf_entry<colcyc_entry<cc2::R_SET>>},
                                   {cc2::WAKE, leaf_entry<colcyc_entry<cc2::WAKE>>},
                                   {cc2::CHECK, leaf_entry<colcyc_entry<cc2::CHECK>>},
                                   {cc2::RESTUFF, leaf_entry<colcyc_entry<cc2::RESTUFF>>}})
        if (!gsp_native_register(addr, 1, fn, "color cycle (__blk45 #loop)")) {
            error = "cannot register native color cycle";
            return false;
        }
    if (!register_leaves(sym, error, {{"pal_set", 0xFF815490u, leaf_entry<pal_set>},
                                      {"pal_getf", PAL_GETF, leaf_entry<pal_getf>},
                                      {"pal_transfer", PAL_TRANSFER, leaf_entry<pal_transfer>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {fd::UP, leaf_entry<fade_entry<fd::UP>>},
        {fd::DOWN, leaf_entry<fade_entry<fd::DOWN>>},
        {fd::UP_HALF, leaf_entry<fade_entry<fd::UP_HALF>>},
        {fd::DOWN_HALF, leaf_entry<fade_entry<fd::DOWN_HALF>>},
        {fd::DO_FADE, leaf_entry<fade_entry<fd::DO_FADE>>},
        {fd::LOOP, leaf_entry<fade_entry<fd::LOOP>>},
        {fd::NEXT_PAL, leaf_entry<fade_entry<fd::NEXT_PAL>>},
        {fd::COPY, leaf_entry<fade_entry<fd::COPY>>},
        {fd::R_SET, leaf_entry<fade_entry<fd::R_SET>>},
        {fd::DONE, leaf_entry<fade_entry<fd::DONE>>},
        {fd::WAKE, leaf_entry<fade_entry<fd::WAKE>>},
        {GFP4, leaf_entry<pal_getf_entry<GFP4>>},          {GFP4_DSJ, leaf_entry<pal_getf_entry<GFP4_DSJ>>},
        {PC_ENTRY, leaf_entry<pal_clean_entry<PC_ENTRY>>}, {PC_LP, leaf_entry<pal_clean_entry<PC_LP>>},
        {PC_CP20, leaf_entry<pal_clean_entry<PC_CP20>>},   {PC_NEXT1, leaf_entry<pal_clean_entry<PC_NEXT1>>},
        {PC_CP30, leaf_entry<pal_clean_entry<PC_CP30>>},   {PC_CP50, leaf_entry<pal_clean_entry<PC_CP50>>},
        {PC_NEXT2, leaf_entry<pal_clean_entry<PC_NEXT2>>}, {PC_CP60, leaf_entry<pal_clean_entry<PC_CP60>>},
        {PC_R_IGNORE, leaf_entry<pal_clean_entry<PC_R_IGNORE>>},
        {PC_CP70A, leaf_entry<pal_clean_entry<PC_CP70A>>}, {PC_CP80, leaf_entry<pal_clean_entry<PC_CP80>>},
        {PC_CP90, leaf_entry<pal_clean_entry<PC_CP90>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "pal_getf / pal_clean (an entry or a loop block)")) {
            error = "cannot register native pal_clean entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native
