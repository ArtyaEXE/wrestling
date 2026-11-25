// ROPES.ASM: the ring ropes. A process per rope set runs #tightloop every tick: rope_update for each of 4 ropes
// steps that rope's animation script (sequences of frames, repeated, chained by gotos) and shows the frame on the
// rope's two objects with fastanic.
//
// No stack calls here: rope_update is entered with `exgpc a10` and leaves with `jump a10`, fastanic is entered with
// `exgpc a14` (a1 holds its address) and leaves with `jump a14`. The native code runs them in place: an exchange
// with the expected routine just goes on into its native body, a jump back goes on at the return block.
#include "native/native.h"

#include <initializer_list>
#include <iterator>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// Rope data (a5): object, second object, script pointer and count, sequence pointer and count.
constexpr uint32_t PD_OBJ2 = 0x20, PD_SCPTR = 0x40, PD_SCCNT = 0x60, PD_SQPTR = 0x70, PD_SQCNT = 0x90;
constexpr uint32_t OID = 0x190;
constexpr int SUBHORZ_BIT = 4;
// Objects and image headers (as in change_image).
constexpr uint32_t OCTRL = 0xF0, OSAG = 0x110, OSIZE = 0x130, OIMG = 0x170, ODOFF = 0x220;
constexpr uint32_t ISIZE = 0x00, IANIOFF = 0x20, ISAG = 0x40, ICTRL = 0x60, ROM = 0x07800000u;

constexpr uint32_t TIGHTLOOP = 0xFF97C9C0u, TIGHT_NEXT = 0xFF97C9E0u, TIGHT_END = 0xFF97CA00u,
                   MAIN_LOOP = 0xFF97C8F0u, MAIN_WAKE = 0xFF97C930u, ROPE_UPDATE = 0xFF97CA10u, FASTANIC = 0xFF97CEA0u;

Probe p_rope_idle("rope_update: no script / no object"), p_rope_hold("rope_update: holds the frame");
Probe p_rope_frame("rope_update: next frame"), p_rope_seq_goto("rope_update: sequence goto");
Probe p_rope_repeat("rope_update: sequence repeated"), p_rope_next_seq("rope_update: next sequence");
Probe p_rope_script_goto("rope_update: script goto"), p_rope_script_end("rope_update: end of script");
Probe p_rope_fb("rope_update: front/back rope (one image)"), p_rope_side("rope_update: side rope (two images)");
Probe p_rope_tick("ropes #main_loop: a tick");
Probe p_fastanic_error("fastanic: bad image (original logs it)"), p_tight_other("ropes #tightloop: a9 not rope_update");

// EXGPC Rn: Rn = return_addr, go to the old Rn. If that is `expected` the native body runs on (true); otherwise pc
// is set and the native code gives up (false).
bool exgpc(gsp_t *c, int reg, uint32_t return_addr, uint32_t expected)
{
    const uint32_t to = c->r[reg];
    c->r[reg] = return_addr;
    c->pc = to;
    return to == expected;
}

}  // namespace

// a0 = image, a8 = object: the object shows it (offset, image, size, sprite data, pixel size). Leaves by jump a14.
bool fastanic(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(FASTANIC, 2);
    gsp_sub(c, c->r[A0], ROM, 0);
    if (c->c) {
        hit(p_fastanic_error);
        continue_original(c, 0xFF97CFF0u);                          // #anierr: ERRORLOG
        return false;
    }
    LEAF_BLK(0xFF97CEE0u, 7);
    gsp_st(c, c->r[A8] + ODOFF, 1, gsp_ld(c, c->r[A0] + IANIOFF, 1));
    gsp_st(c, c->r[A8] + OIMG, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OSIZE, 1, gsp_ld(c, c->r[A0] + ISIZE, 1));
    gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A0] + ISAG, 1));
    c->fs[0] = 5;                                                   // setf 5,0,0
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + OCTRL + 7, 0, gsp_ld(c, c->r[A0] + ICTRL + 7, 0));
    c->fs[0] = 16;                                                  // setf 16,1,0
    c->fe[0] = 1;
    LEAF_BLK(0xFF97CFE0u, 1);
    c->pc = c->r[A14];                                              // jump a14
    return true;
}

// a5 = one rope's data, a1 = fastanic. Leaves by jump a10 (pc set, true).
bool rope_update(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ROPE_UPDATE, 2);
    c->r[A6] = mov_ld(c, c->r[A5] + PD_SQCNT, 0);
    if (c->z) goto idle;
    LEAF_BLK(0xFF97CA40u, 2);
    c->r[A8] = mov_ld(c, c->r[A5], 1);                              // PD_OBJ
    if (c->z) goto idle;
    LEAF_BLK(0xFF97CA60u, 2);
    c->r[A6] = gsp_sub(c, c->r[A6], 1, 0);
    if (!c->z) {                                                    // #hold_current_frame
        hit(p_rope_hold);
        LEAF_BLK(0xFF97CC20u, 2);
        gsp_st(c, c->r[A5] + PD_SQCNT, 0, c->r[A6]);
        c->pc = c->r[A10];
        return true;
    }
new_sequence_frame:
    LEAF_BLK(0xFF97CA80u, 3);
    c->r[A6] = mov_ld(c, c->r[A5] + PD_SQPTR, 1);
    c->r[A7] = mov_ld(c, c->r[A6], 0);                              // ticks (>0), goto (<0), end (0)
    c->r[A6] += c->fs[0];
    if (is_p(c)) goto next_frame;
    LEAF_BLK(0xFF97CAC0u, 1);
    if (c->n) {                                                     // #sequence_goto
        hit(p_rope_seq_goto);
        LEAF_BLK(0xFF97CBE0u, 2);
        gsp_st(c, c->r[A5] + PD_SQPTR, 1, gsp_ld(c, c->r[A6], 1));
        goto new_sequence_frame;
    }
    LEAF_BLK(0xFF97CAD0u, 3);                                       // #end_of_sequence
    c->r[A6] = mov_ld(c, c->r[A5] + PD_SCCNT, 0);
    c->r[A6] = gsp_sub(c, c->r[A6], 1, 0);
    if (!c->z) goto repeat_sequence;
new_sequence:
    hit(p_rope_next_seq);
    LEAF_BLK(0xFF97CB10u, 5);
    c->r[A6] = mov_ld(c, c->r[A5] + PD_SCPTR, 1);
    c->r[A6] = gsp_add(c, c->r[A6], 0x30, 0);
    gsp_st(c, c->r[A5] + PD_SCPTR, 1, c->r[A6]);
    c->r[A6] = mov_ld(c, c->r[A6], 0);                              // repetitions (>0), goto (<0), end (0)
    if (is_p(c)) goto repeat_sequence;
    LEAF_BLK(0xFF97CB90u, 1);
    if (c->n) {                                                     // #script_goto
        hit(p_rope_script_goto);
        LEAF_BLK(0xFF97CDB0u, 3);
        c->r[A6] = mov_ld(c, c->r[A5] + PD_SCPTR, 1);
        gsp_st(c, c->r[A5] + PD_SCPTR, 1, gsp_ld(c, c->r[A6] + 0x10, 1));
        goto new_sequence;
    }
    hit(p_rope_script_end);                                         // #end_of_script: the rope stops
    LEAF_BLK(0xFF97CBA0u, 2);
    c->r[A14] = 0;
    c->z = 1;
    gsp_st(c, c->r[A5] + PD_SQCNT, 1, 0);
    goto done;
idle:
    hit(p_rope_idle);
done:
    LEAF_BLK(0xFF97CBD0u, 1);
    c->pc = c->r[A10];
    return true;

repeat_sequence:
    hit(p_rope_repeat);
    LEAF_BLK(0xFF97CE10u, 6);
    gsp_st(c, c->r[A5] + PD_SCCNT, 0, c->r[A6]);
    c->r[A6] = mov_ld(c, c->r[A5] + PD_SCPTR, 1);
    c->r[A6] = gsp_add(c, c->r[A6], 0x10, 0);
    c->r[A6] = mov_ld(c, c->r[A6], 1);
    gsp_st(c, c->r[A5] + PD_SQPTR, 1, c->r[A6]);
    goto new_sequence_frame;

next_frame:                                                         // a7 = ticks to hold it, a6 -> its images
    hit(p_rope_frame);
    LEAF_BLK(0xFF97CC50u, 4);
    c->r[A14] = mov_ld(c, c->r[A8] + OID, 0);
    gsp_st(c, c->r[A5] + PD_SQCNT, 0, c->r[A7]);
    c->z = !((c->r[A14] >> SUBHORZ_BIT) & 1);
    if (c->z) {                                                     // side rope: the frame names two images
        hit(p_rope_side);
        LEAF_BLK(0xFF97CCB0u, 3);
        c->r[A7] = mov_ld(c, c->r[A6], 1);
        c->r[A6] += c->fs[1];
        c->r[A0] = mov_ld(c, c->r[A7], 1);
        c->r[A7] += c->fs[1];
        c->r[A4] = mov_ld(c, c->r[A7], 1);
    } else {                                                        // front/back rope: one image for both
        hit(p_rope_fb);
        LEAF_BLK(0xFF97CD80u, 3);
        c->r[A0] = mov_ld(c, c->r[A6], 1);
        c->r[A6] += c->fs[1];
        c->r[A4] = mov(c, c->r[A0]);
    }
    LEAF_BLK(0xFF97CCE0u, 2);                                       // #rope_common: both objects
    c->r[A14] = mov(c, c->r[A1]);
    if (!exgpc(c, A14, 0xFF97CD00u, FASTANIC) || !fastanic(c, blk)) return false;
    LEAF_BLK(0xFF97CD00u, 4);
    c->r[A8] = mov_ld(c, c->r[A5] + PD_OBJ2, 1);
    c->r[A0] = mov(c, c->r[A4]);
    c->r[A14] = mov(c, c->r[A1]);
    if (!exgpc(c, A14, 0xFF97CD50u, FASTANIC) || !fastanic(c, blk)) return false;
    LEAF_BLK(0xFF97CD50u, 2);
    gsp_st(c, c->r[A5] + PD_SQPTR, 1, c->r[A6]);
    c->pc = c->r[A10];
    return true;
}

namespace {

bool rope_main_at(gsp_t *c, Blocks &blk, uint32_t at);

// #tightloop of the rope process: a2 ropes from a5 (a3 bytes apart), rope_update in a9; then back to #main_loop.
bool tightloop(gsp_t *c, Blocks &blk)
{
    do {
        LEAF_BLK(TIGHTLOOP, 2);
        c->r[A10] = mov(c, c->r[A9]);
        if (!exgpc(c, A10, TIGHT_NEXT, ROPE_UPDATE)) {
            hit(p_tight_other);
            return false;
        }
        if (!rope_update(c, blk)) return false;
        LEAF_BLK(TIGHT_NEXT, 2);
        c->r[A5] = gsp_add(c, c->r[A5], c->r[A3], 0);
    } while (--c->r[A2] != 0);                                      // dsjs
    LEAF_BLK(TIGHT_END, 1);                                         // jruc #main_loop
    return rope_main_at(c, blk, MAIN_LOOP);
}

// The rope process's #main_loop (SLEEPK 1) and its wake: the four ropes from #RED_OBJ, then #tightloop.
bool rope_main_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == MAIN_WAKE) {
        hit(p_rope_tick);
        LEAF_BLK(MAIN_WAKE, 5);
        c->r[A5] = mov(c, c->r[A13]);
        c->r[A5] = gsp_add(c, c->r[A5], 0x120, 0);                  // #RED_OBJ
        c->r[A1] = mov(c, FASTANIC);
        c->r[A3] = mov(c, 0xB0);                                    // PDBLKSIZ
        c->r[A2] = 4;                                               // movk
        return tightloop(c, blk);
    }
    LEAF_BLK(MAIN_LOOP, 2);
    c->r[A0] = 1;                                                   // movk: SLEEPK 1
    call_original(c, 0xFF818480u, MAIN_WAKE);                       // calla PRCSLP
    return false;
}
// new_command_wake (the rope process woken by XFERPROC): ROPE_ACTION's (priority, script) pairs for the red,
// white, blue rope and the shadow (if it has one); a pair at least as high as the rope's priority starts that
// script (count, sequence). Then #main_loop.
constexpr uint32_t NCW = 0xFF97B330u, NCW_SHADOW = 0xFF97B6E0u, NCW_END = 0xFF97B840u;
Probe p_ncw("new_command_wake"), p_ncw_set("new_command_wake: a rope's new script");
bool new_command_wake(gsp_t *c, Blocks &blk)
{
    hit(p_ncw);
    for (int k = 0; k < 4; k++) {
        const uint32_t base = 0x160 + 0xB0 * static_cast<uint32_t>(k);   // #<ROPE>_SCPTR
        uint32_t check, set;
        if (k == 0) {
            check = NCW;
            set = NCW + 0x80;
            LEAF_BLK(check, 6);
            c->r[A0] = mov_ld(c, c->r[A13] + 0x100, 1);             // ROPE_ACTION
        } else if (k < 3) {
            check = 0xFF97B480u + 0x130 * static_cast<uint32_t>(k - 1);
            set = check + 0x60;
            LEAF_BLK(check, 5);
        } else {
            LEAF_BLK(NCW_SHADOW, 2);
            c->r[A14] = mov_ld(c, c->r[A13] + 0x330, 1);            // #SHAD_OBJ
            if (c->z) break;
            check = NCW_SHADOW + 0x30;
            set = check + 0x60;
            LEAF_BLK(check, 5);
        }
        c->r[A14] = mov_ld(c, c->r[A0], 0);
        c->r[A0] += c->fs[0];
        c->r[A1] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        c->r[A2] = mov_ld(c, c->r[A13] + base + 0x60, 0);           // PRIORITY
        gsp_sub(c, c->r[A2], c->r[A14], 0);
        if (is_gt(c)) continue;
        hit(p_ncw_set);
        LEAF_BLK(set, 8);
        gsp_st(c, c->r[A13] + base + 0x60, 0, c->r[A14]);
        gsp_st(c, c->r[A13] + base, 1, c->r[A1]);                   // SCPTR
        c->r[A2] = mov_ld(c, c->r[A1], 0);
        c->r[A1] += c->fs[0];
        gsp_st(c, c->r[A13] + base + 0x20, 0, c->r[A2]);            // SCCNT
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        gsp_st(c, c->r[A13] + base + 0x30, 1, c->r[A2]);            // SQPTR
        c->r[A2] = 1;                                               // movk
        gsp_st(c, c->r[A13] + base + 0x50, 0, c->r[A2]);            // SQCNT
    }
    LEAF_BLK(NCW_END, 1);                                           // jruc #main_loop
    return rope_main_at(c, blk, MAIN_LOOP);
}

template <uint32_t A>
bool rope_main_entry(gsp_t *c, Blocks &blk)
{
    return rope_main_at(c, blk, A);
}

}  // namespace

// ---- MPROC.ASM XFERPROC, ROPES.ASM rope_command ---------------------------------------------------------------------
namespace rc {
constexpr uint32_t XFERPROC = 0xFF818F80u, PROCWAKEERR = 0xFF819100u, ROPE_COMMAND = 0xFF97D210u,
                   COMMAND_TABLE = 0xFF97D690u, SSPRING = 0xFF97DB10u, DSPRING = 0xFF97DF70u,
                   NEW_COMMAND_WAKE = 0xFF97B330u, ROPE_DONE = 0xFF97D660u;
constexpr uint32_t ROM_START = 0x07800000u, PDATA = 0x100, SPRCSIZ = 0x1380, PRCSIZ_LESS = 0xFFFFF280u, ROPE_COMMANDS = 6,
                   ROPE_BOUNCEUD = 0, ROPE_ACTION = 0x100, PROCID = 0x20, PA8 = 0xC0, PA9 = 0xA0, PA10 = 0x80,
                   PA11 = 0x60;
constexpr int B0 = 16;
uint32_t sprcstr, front_rproc;
Probe p_xp("XFERPROC"), p_xp_super("XFERPROC: a super process"), p_xp_err("XFERPROC: wake below ROM (original)");
Probe p_rc("rope_command"), p_rc_invalid("rope_command: no script for it"), p_rc_noproc("rope_command: no rope process");
Probe p_rc_spring("rope_command: side spring"), p_rc_updown("rope_command: up-down shake");

// mmtm Rp,list (in list order, pre-decrement), mmfm Rp,list (reverse order, post-increment): no flags
void mmtm(gsp_t *c, int rp, std::initializer_list<int> regs)
{
    for (int r : regs) {
        c->r[rp] -= 32;
        gsp_wr(c, c->r[rp], 32, c->r[r]);
    }
}
void mmfm(gsp_t *c, int rp, std::initializer_list<int> regs)
{
    for (auto it = std::rbegin(regs); it != std::rend(regs); ++it) {
        c->r[*it] = gsp_rd(c, c->r[rp], 32);
        c->r[rp] += 32;
    }
}
}  // namespace rc

// a0 = process, a1 = new PID, a7 = wake address, a8-a11 for it: the process wakes there next tick. A14, B0 trashed.
bool xferprc0(gsp_t *c, Blocks &blk);
bool xferproc(gsp_t *c, Blocks &blk)
{
    using namespace rc;
    hit(p_xp);
    LEAF_BLK(XFERPROC, 1);
    c->r[B0] = mov(c, c->r[A12]);
    return xferprc0(c, blk);
}

// MPROC.ASM GETPRC: a process from FREE, linked after a13 on the active list, then set up as XFERPROC does (a1 = id,
// a7 = wake address, a8-a11 its registers). None free (nonelft: ERRORLOG): the original.
constexpr uint32_t GETPRC = 0xFF818B80u, NONELFT = 0xFF818C40u, FREE_A = 0x01000020u;
Probe p_gp("GETPRC: a process"), p_gp_none("GETPRC: none free (the original)");
bool getprc(gsp_t *c, Blocks &blk)
{
    using namespace rc;
    hit(p_gp);
    LEAF_BLK(GETPRC, 3);
    c->r[B0] = mov(c, c->r[A12]);
    c->r[A0] = mov_ld(c, FREE_A, 1);
    if (c->z) {
        hit(p_gp_none);
        continue_original(c, NONELFT);
        return false;
    }
    LEAF_BLK(0xFF818BD0u, 5);
    c->r[A14] = mov_ld(c, c->r[A0], 1);
    gsp_st(c, FREE_A, 1, c->r[A14]);
    gsp_st(c, c->r[A0], 1, gsp_ld(c, c->r[A13], 1));
    gsp_st(c, c->r[A13], 1, c->r[A0]);
    return xferprc0(c, blk);                                        // jruc xferprc0
}

bool xferprc0(gsp_t *c, Blocks &blk)
{
    using namespace rc;
    LEAF_BLK(0xFF818F90u, 2);                                       // xferprc0
    gsp_sub(c, c->r[A7], ROM_START, 0);
    if (c->c) {
        hit(p_xp_err);
        continue_original(c, PROCWAKEERR);
        return false;
    }
    LEAF_BLK(0xFF818FD0u, 6);
    c->r[A14] = mov(c, c->r[A0]);
    c->r[A14] = gsp_add(c, c->r[A14], PDATA, 0);
    c->r[A12] = mov(c, c->r[A0]);
    c->r[A12] = gsp_add(c, c->r[A12], SPRCSIZ, 0);
    gsp_sub(c, c->r[A0], sprcstr, 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF819070u, 1);
        c->r[A12] = gsp_add(c, c->r[A12], PRCSIZ_LESS, 0);
    } else {
        hit(p_xp_super);
    }
    LEAF_BLK(0xFF819090u, 4);                                       // #superproc
    mmtm(c, A14, {A7, A8, A9, A10, A11, A12});
    c->r[A12] = 1;                                                  // movk
    c->r[A14] -= c->fs[0];
    gsp_st(c, c->r[A14], 0, c->r[A12]);
    c->r[A14] -= c->fs[0];
    gsp_st(c, c->r[A14], 0, c->r[A1]);
    LEAF_BLK(0xFF8190E0u, 2);                                       // getpx
    c->r[A12] = mov(c, c->r[B0]);
    leaf_rets(c);
    return true;
}

// a0 = rope bank, a1 = command, a2 = its variant, a3 = position (side springs): start that rope script on the rope's
// process (XFERPROC to new_command_wake). Registers kept.
bool rope_command(gsp_t *c, Blocks &blk)
{
    using namespace rc;
    hit(p_rc);
    LEAF_BLK(ROPE_COMMAND, 12);
    mmtm(c, GSP_SP, {A0, A1, A2, A3, A4, A7, A10});
    c->r[A5] = mov(c, c->r[A0]);
    c->r[A5] = gsp_sll(c, c->r[A5], 5);
    c->r[A14] = ROPE_COMMANDS;                                      // movk
    gsp_mpyu(c, A14, A5);
    c->r[A4] = mov(c, c->r[A5]);
    c->r[A4] = gsp_add(c, c->r[A4], COMMAND_TABLE, 0);
    c->r[A14] = mov(c, c->r[A1]);
    c->r[A14] = gsp_sll(c, c->r[A14], 5);
    c->r[A4] = gsp_add(c, c->r[A4], c->r[A14], 0);
    c->r[A4] = mov_ld(c, c->r[A4], 1);
    if (c->z) {
        hit(p_rc_invalid);
        goto done;
    }
    LEAF_BLK(0xFF97D300u, 5);
    c->r[A5] = mov(c, c->r[A0]);
    c->r[A5] = gsp_sll(c, c->r[A5], 5);
    c->r[A5] = gsp_add(c, c->r[A5], front_rproc, 0);
    c->r[A5] = mov_ld(c, c->r[A5], 1);
    if (c->z) {
        hit(p_rc_noproc);
        goto done;
    }
    {
        LEAF_BLK(0xFF97D370u, 2);
        gsp_sub(c, c->r[A4], SSPRING, 0);
        bool spring = c->z;
        if (!spring) {
            LEAF_BLK(0xFF97D3B0u, 2);
            gsp_sub(c, c->r[A4], DSPRING, 0);
            spring = c->z;
        }
        if (spring) {                                               // which side spring: by position
            hit(p_rc_spring);
            for (;;) {
                LEAF_BLK(0xFF97D400u, 3);                           // #sloop
                c->r[A14] = mov_ld(c, c->r[A4], 1);
                c->r[A4] += c->fs[1];
                gsp_sub(c, c->r[A3], c->r[A14], 0);
                if (is_lt(c)) break;
                LEAF_BLK(0xFF97D430u, 2);
                c->r[A4] = gsp_add(c, c->r[A4], 0xC0, 0);           // addi 20h*6,a4
            }
            LEAF_BLK(0xFF97D460u, 5);                               // #sfound
            c->r[A14] = mov(c, c->r[A2]);
            c->r[A14] = gsp_sll(c, c->r[A14], 5);
            c->r[A4] = gsp_add(c, c->r[A4], c->r[A14], 0);
            c->r[A4] = mov_ld(c, c->r[A4], 1);
        } else {
            LEAF_BLK(0xFF97D3F0u, 1);                               // jruc #no_spring
            LEAF_BLK(0xFF97D4B0u, 2);
            gsp_sub(c, c->r[A1], ROPE_BOUNCEUD, 0);
            if (c->z) {
                hit(p_rc_updown);
                LEAF_BLK(0xFF97D4E0u, 5);
                c->r[A14] = mov(c, c->r[A2]);
                c->r[A14] = gsp_sll(c, c->r[A14], 5);
                c->r[A4] = gsp_add(c, c->r[A4], c->r[A14], 0);
                c->r[A4] = mov_ld(c, c->r[A4], 1);
            }
        }
    }
    LEAF_BLK(0xFF97D530u, 9);                                       // #script_set
    gsp_st(c, c->r[A5] + ROPE_ACTION, 1, c->r[A4]);
    c->r[A1] = mov_ld(c, c->r[A5] + PROCID, 0);
    c->r[A7] = mov(c, NEW_COMMAND_WAKE);
    c->r[A8] = mov_ld(c, c->r[A5] + PA8, 1);
    c->r[A9] = mov_ld(c, c->r[A5] + PA9, 1);
    c->r[A10] = mov_ld(c, c->r[A5] + PA10, 1);
    c->r[A11] = mov_ld(c, c->r[A5] + PA11, 1);
    c->r[A0] = mov(c, c->r[A5]);
    if (!call_leaf(c, ROPE_DONE, xferproc)) return false;
done:
    LEAF_BLK(ROPE_DONE, 2);
    mmfm(c, GSP_SP, {A0, A1, A2, A3, A4, A7, A10});
    leaf_rets(c);
    return true;
}

bool register_ropes(const SymbolLookup &sym, std::string &error)
{
    rc::sprcstr = need(sym, "SPRCSTR", error);
    rc::front_rproc = need(sym, "front_rproc", error);
    if (!error.empty()) return false;
    if (sym("__blk1#main_loop") != MAIN_LOOP || sym("__blk1#tightloop") != TIGHTLOOP) {
        error = "ROPES.ASM is not laid out as expected (#main_loop / #tightloop)";
        return false;
    }
    return register_leaves(sym, error, {
        {"rope_update", ROPE_UPDATE, leaf_entry<rope_update>},
        {"fastanic", FASTANIC, leaf_entry<fastanic>},
        {"__blk1#tightloop", TIGHTLOOP, leaf_entry<tightloop>},
        {"XFERPROC", rc::XFERPROC, leaf_entry<xferproc>},
        {"rope_command", rc::ROPE_COMMAND, leaf_entry<rope_command>},
        {"GETPRC", GETPRC, leaf_entry<getprc>},
        {"new_command_wake", NCW, leaf_entry<new_command_wake>},
    }) && gsp_native_register(MAIN_LOOP, 1, leaf_entry<rope_main_entry<MAIN_LOOP>>, "ropes #main_loop") &&
           gsp_native_register(MAIN_WAKE, 1, leaf_entry<rope_main_entry<MAIN_WAKE>>, "ropes #main_loop: wake");
}

}  // namespace wwf::native
