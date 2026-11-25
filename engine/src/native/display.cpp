// DISPLAY.ASM: the DMA queue of the display (the system layer: how a frame's objects reach the blitter).
//  - dma_objlst2d (DISPLAY calls it per object list): for each displayed object the screen position (world or screen
//    relative, display offset, flipped), the clipping against the window (A14 top-left, A13 bottom-right; clipped
//    images skip into the image data), and the six DMA registers pushed on the DMA queue (A4); the first entry while
//    the blitter is idle starts it by `trap 1`;
//  - dma_irq (the DMA interrupt, B-file registers: B12 the DMA registers' end, B13 the queue count - 1, B14 the next
//    entry): load the next entry into the DMA registers (writing the control register starts the blit), or, queue
//    empty, disable the DMA interrupt. (Its code after the first RETI - present_pos, do_shadows - is dead.)
// The emulated blitter finishes at once, so every queued object is a `trap 1`, the interrupt and its RETI to #dmaok:
// all three are native (the trap and the interrupt still go through the core).
#include "native/native.h"

#include <string>
#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };
constexpr int B0 = 16, B2 = 18, B4 = 20, B5 = 21, B11 = 27, B12 = 28, B13 = 29, B14 = 30;

constexpr uint32_t DMA_IRQ = 0xFF800000u, DO_SHADOWS = 0xFF8001A0u, INTENB1 = 0xC0000111u;
constexpr uint32_t OFLAGS = 0xE0, OSCALE = 0x240, OYVAL = 0xA0, OXPOS = 0x90, ODOFF = 0x220;
constexpr int B_NODISP = 7, B_SCRNREL = 13, B_BOBJ = 14, B_FLIPH = 4, B_ZEROCOMP = 7;

Probe p_irq("dma_irq: next queue entry to the blitter"), p_irq_done("dma_irq: queue empty: DMA interrupt off");
Probe p_ol("dma_objlst2d: an object"), p_ol_nodisp("dma_objlst2d: not displayed"),
    p_ol_world("dma_objlst2d: world relative"), p_ol_bobj("dma_objlst2d: background object"),
    p_ol_flip("dma_objlst2d: flipped"), p_ol_clip("dma_objlst2d: clipped"), p_ol_out("dma_objlst2d: clipped away"),
    p_ol_zc("dma_objlst2d: clipped, zero compression (no skip)"), p_ol_narrow("dma_objlst2d: clipped to 8 wide or less"),
    p_ol_skip("dma_objlst2d: clipped: skip into the image"), p_ol_start("dma_objlst2d: blitter idle: trap 1"),
    p_ol_busy("dma_objlst2d: queued behind others");
Probe p_bg("dma_background: a block"), p_bg_vflip("dma_background: vertically flipped");

inline uint32_t movx(uint32_t d, uint32_t s) { return (d & 0xFFFF0000u) | (s & 0xFFFFu); }
inline uint32_t movy(uint32_t d, uint32_t s) { return (d & 0xFFFFu) | (s & 0xFFFF0000u); }

void reti(gsp_t *c)
{
    gsp_set_st(c, gsp_pop(c));
    c->pc = gsp_pop(c);
}

DmaDrawFn dma_draw_fn = nullptr;
void *dma_draw_user = nullptr;
constexpr uint32_t DMA_REGS = 0x01A00000u;  // DMAOFFST, the first register
Probe p_irq_direct("dma_irq: the entry straight to the engine's blitter");

}  // namespace

namespace {
video::Screen *the_screen = nullptr;
}
void set_screen(video::Screen *s) { the_screen = s; }
video::Screen *screen() { return the_screen; }

namespace {
InputWordFn input_fn = nullptr;
void *input_user = nullptr;
}
void set_input_words(InputWordFn fn, void *user)
{
    input_fn = fn;
    input_user = user;
}
uint32_t in_word(gsp_t *c, int which, uint32_t board_addr)
{
    if (!input_fn || c->fs[0] != 16) return mov_ld(c, board_addr, 0);
    const uint32_t w = input_fn(input_user, which, board_addr);
    return mov(c, c->fe[0] ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w))) : (w & 0xFFFFu));
}

void set_dma_draw(DmaDrawFn fn, void *user)
{
    dma_draw_fn = fn;
    dma_draw_user = user;
}

// The DMA interrupt.
bool dma_irq_done(gsp_t *c, Blocks &blk);
bool dma_irq(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(DMA_IRQ, 9);
    uint32_t val[6], dst[6];
    for (int i = 0; i < 6; i++) {                                   // move -*b14,-*b12,L (x6): the last one starts it
        c->r[B14] -= c->fs[1];
        val[i] = gsp_ld(c, c->r[B14], 1);
        c->r[B12] -= c->fs[1];
        dst[i] = c->r[B12];
    }
    // the entry fills the registers DMAOFFST.. DMASCALEY (12 words, 32 bits a move, from the top down): to the
    // engine's blitter at once; anything else (never seen) the way the original writes it
    bool direct = dma_draw_fn != nullptr && c->fs[1] == 32;
    for (int i = 0; i < 6 && direct; i++) direct = dst[i] == DMA_REGS + 32u * static_cast<uint32_t>(5 - i);
    if (direct) {
        hit(p_irq_direct);
        uint16_t regs[12];
        for (int i = 0; i < 6; i++) {
            regs[2 * (5 - i)] = static_cast<uint16_t>(val[i]);
            regs[2 * (5 - i) + 1] = static_cast<uint16_t>(val[i] >> 16);
        }
        dma_draw_fn(dma_draw_user, regs);
    } else {
        for (int i = 0; i < 6; i++) gsp_st(c, dst[i], 1, val[i]);
    }
    c->r[B12] = gsp_add(c, c->r[B12], 0xC0, 0);
    c->r[B13] = gsp_sub(c, c->r[B13], 1, 0);
    if (c->n) {
        hit(p_irq_done);
        return dma_irq_done(c, blk);
    }
    hit(p_irq);
    LEAF_BLK(0xFF8000A0u, 1);
    reti(c);
    return true;
}
// dma_irq's #done (the queue empty), also an entry (back from a stop there).
bool dma_irq_done(gsp_t *c, Blocks &blk)
{
    {
        LEAF_BLK(0xFF800130u, 5);                                   // #done
        c->fs[0] = 1;                                               // setf 1,0,0
        c->fe[0] = 0;
        gsp_st(c, INTENB1, 0, c->r[B12]);                           // clear X1E
        c->r[B13] = 0;
        c->z = 1;
        c->r[B13] = gsp_sub(c, c->r[B13], 1, 0);
        reti(c);
        return true;
    }
}

// TRAP 1 from native code (a DMA queue starting the blitter): the trap and the DMA interrupt run right here, as the
// core would run them (the same pushes, the same blocks and checks), without going back to the core in between.
bool dma_trap(gsp_t *c, Blocks &blk, uint32_t return_pc)
{
    gsp_trap(c, 1, return_pc);                                      // return pc and ST pushed, interrupts off
    if (c->pc != DMA_IRQ) return false;
    if (!dma_irq(c, blk)) return false;                             // stopped inside: the core goes on there
    return c->pc == return_pc;
}

namespace {

// The block addresses of a DMA queue loop: dma_objlst2d (objects) and dma_background (background blocks: no
// NODISP / background-object / display-offset tests, a fixed 1:1 scale, vertical flipping too, no HUD patch).
struct ListAddrs {
    bool bg;
    uint32_t entry, entry_n, lp, load, load_n, world, noscl, odoff, flip0, noflip0;
    uint32_t clip, c_movy, c_bot, c_movx, c_right, top, top_y, no_top, left, left_x, no_left;
    uint32_t clipped, yle, zc, zc_restore, nozc, narrow, no_x_clip, xflip, no_x_flip, yflip, srl, mpy, t0, mov8,
        not8;
    uint32_t noclip, wflip, b300, hflip, queue, start, idle2, trap, dmaok, nxt, rets;
};
const ListAddrs OBJ2D = {false, 0xFF800210u, 1, 0xFF800300u, 0xFF800340u, 10, 0xFF800420u, 0xFF800440u,
                         0xFF800460u, 0xFF8004A0u, 0xFF8004F0u,
                         0xFF800500u, 0xFF800550u, 0xFF800560u, 0xFF800570u, 0xFF800580u, 0xFF8005B0u, 0xFF8005E0u,
                         0xFF8005F0u, 0xFF800600u, 0xFF800630u, 0xFF800640u,
                         0xFF800670u, 0xFF8006A0u, 0xFF8006B0u, 0xFF8006D0u, 0xFF8006F0u, 0xFF800730u, 0xFF800760u,
                         0xFF8007A0u, 0xFF8007E0u, 0, 0xFF8007E0u, 0xFF800800u, 0xFF800820u, 0xFF800870u, 0xFF800880u,
                         0xFF8008C0u, 0xFF8008E0u, 0xFF800920u, 0, 0xFF800920u, 0xFF800990u, 0xFF800A20u, 0xFF800A40u,
                         0xFF800A50u, 0xFF800A60u, 0xFF800A80u};
const ListAddrs BGND = {true, 0xFF800A90u, 2, 0xFF800B00u, 0xFF800B00u, 9, 0xFF800BC0u, 0, 0, 0, 0,
                        0xFF800BE0u, 0xFF800C30u, 0xFF800C40u, 0xFF800C50u, 0xFF800C60u, 0xFF800C90u, 0xFF800CC0u,
                        0xFF800CD0u, 0xFF800CE0u, 0xFF800D10u, 0xFF800D20u,
                        0xFF800D50u, 0xFF800D80u, 0xFF800D90u, 0xFF800DB0u, 0xFF800DD0u, 0xFF800E10u, 0xFF800E40u,
                        0xFF800E80u, 0xFF800EC0u, 0xFF800EE0u, 0xFF800EF0u, 0xFF800F10u, 0xFF800F30u, 0xFF800F80u,
                        0xFF800F90u,
                        0xFF800FD0u, 0xFF800FF0u, 0xFF801030u, 0xFF801050u, 0xFF8010A0u, 0xFF801110u, 0xFF8011A0u,
                        0xFF8011C0u, 0xFF8011D0u, 0xFF8011E0u, 0xFF801200u};
constexpr int B_FLIPV = 5;


// The loop over the list from `at`: #nxt (0: the next link), #dmaok (back from the trap's interrupt), or any block of
// the loop (back from an interrupt or a stop there: every block is an entry of its own).
bool objlst(gsp_t *c, Blocks &blk, const ListAddrs &a, uint32_t at)
{
    if (at == a.dmaok) goto dmaok;
    if (at == a.nxt || at == 0) goto nxt;
    if (at == a.queue) {
        if (a.bg) goto R_queue_bg;
        goto R_queue_obj;
    }
    if (!a.bg && at == a.lp) goto R_lp;
    if (at == a.load) goto R_load;
    if (at == a.world) goto R_world;
    if (!a.bg && at == a.noscl) goto R_noscl;
    if (!a.bg && at == a.odoff) goto R_odoff;
    if (!a.bg && at == a.flip0) goto R_flip0;
    if (!a.bg && at == a.noflip0) goto R_noflip0;
    if (at == a.clip) goto R_clip;
    if (at == a.c_movy) goto R_c_movy;
    if (at == a.c_bot) goto R_c_bot;
    if (at == a.c_movx) goto R_c_movx;
    if (at == a.c_right) goto R_c_right;
    if (at == a.top) goto R_top;
    if (at == a.top_y) goto R_top_y;
    if (at == a.no_top) goto R_no_top;
    if (at == a.left) goto R_left;
    if (at == a.left_x) goto R_left_x;
    if (at == a.no_left) goto R_no_left;
    if (at == a.clipped) goto R_clipped;
    if (at == a.yle) goto R_yle;
    if (at == a.zc) goto R_zc;
    if (at == a.zc_restore) goto R_zc_restore;
    if (at == a.nozc) goto R_nozc;
    if (at == a.narrow) goto R_narrow;
    if (at == a.no_x_clip) goto R_no_x_clip;
    if (at == a.xflip) goto R_xflip;
    if (a.bg && at == a.no_x_flip) goto R_no_x_flip;
    if (a.bg && at == a.yflip) goto R_yflip;
    if (at == a.srl) goto R_srl;
    if (at == a.mpy) goto R_mpy;
    if (at == a.t0) goto R_t0;
    if (at == a.mov8) goto R_mov8;
    if (at == a.not8) goto R_not8;
    if (at == a.noclip) goto R_noclip;
    if (at == a.wflip) goto R_wflip;
    if (a.bg && at == a.b300) goto R_b300;
    if (a.bg && at == a.hflip) goto R_hflip;
    if (at == a.start) goto R_start;
    if (at == a.idle2) goto R_idle2;
    if (at == a.trap) goto R_trap;
    return false;
    for (;;) {
        hit(a.bg ? p_bg : p_ol);
        if (!a.bg) {
            R_lp:
            LEAF_BLK(a.lp, 3);                                      // #lp
            c->r[A1] = mov_ld(c, c->r[A0] + OFLAGS, 0);
            c->z = !((c->r[A1] >> B_NODISP) & 1);
            if (!c->z) {
                hit(p_ol_nodisp);
                goto nxt;
            }
        }
        R_load:
        LEAF_BLK(a.load, (int32_t)a.load_n);
        if (!a.bg) c->r[A5] = mov_ld(c, c->r[A0] + OSCALE, 1);
        c->r[A3] = mov(c, c->r[B5]);
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A0], 0);
        c->r[A1] = mov_ld(c, c->r[A3], 0);                          // move *a3+,a1
        c->r[A3] += c->fs[0];
        for (int r : {A12, A11, A9, A8}) {                          // mmfm a3,a12,a11,a9,a8
            c->r[r] = gsp_rd(c, c->r[A3], 32);
            c->r[A3] += 32;
        }
        c->r[A10] = mov_ld(c, c->r[A0] + OYVAL, 1);
        c->r[A2] = mov_ld(c, c->r[A0] + OXPOS, 0);
        c->r[A10] = movx(c->r[A10], c->r[A2]);
        c->z = !((c->r[A1] >> B_SCRNREL) & 1);
        if (c->z) {
            hit(p_ol_world);
            R_world:
            LEAF_BLK(a.world, 2);
            c->r[A6] = mov(c, c->r[B4]);
            c->r[A10] = gsp_subxy(c, c->r[A10], c->r[A6]);
        }
        if (!a.bg) {
            R_noscl:
            LEAF_BLK(a.noscl, 2);                                   // #noscl
            c->z = !((c->r[A1] >> B_BOBJ) & 1);
            if (!c->z) {
                hit(p_ol_bobj);
            } else {
                R_odoff:
                LEAF_BLK(a.odoff, 3);
                c->r[A3] = mov_ld(c, c->r[A0] + ODOFF, 1);
                c->z = !((c->r[A12] >> B_FLIPH) & 1);
                if (!c->z) {
                    hit(p_ol_flip);
                    R_flip0:
                    LEAF_BLK(a.flip0, 5);
                    c->r[A2] = movx(c->r[A2], c->r[A3]);
                    c->r[A2] = gsp_sub(c, 0, c->r[A2], 0);
                    c->r[A2] = gsp_sub(c, c->r[A2], 1, 0);
                    c->r[A2] = gsp_addxy(c, c->r[A2], c->r[A9]);
                    c->r[A3] = movx(c->r[A3], c->r[A2]);
                }
                R_noflip0:
                LEAF_BLK(a.noflip0, 1);                             // #no_x_flip0
                c->r[A10] = gsp_subxy(c, c->r[A10], c->r[A3]);
            }
        }
        R_clip:
        LEAF_BLK(a.clip, 5);                                        // the clips
        c->r[A3] = 0;
        c->z = 1;
        c->r[A2] = mov(c, c->r[A10]);
        c->r[A2] = gsp_addxy(c, c->r[A2], c->r[A9]);
        c->r[A2] = gsp_subxy(c, c->r[A2], c->r[A13]);
        if (c->c) {                                                 // jrynn: no bottom clip if y negative
            R_c_movy:
            LEAF_BLK(a.c_movy, 1);
            c->r[A2] = movy(c->r[A2], c->r[A3]);
        }
        R_c_bot:
        LEAF_BLK(a.c_bot, 1);                                       // #clip_bot
        if (c->v) {                                                 // jrxnn
            R_c_movx:
            LEAF_BLK(a.c_movx, 1);
            c->r[A2] = movx(c->r[A2], c->r[A3]);
        }
        R_c_right:
        LEAF_BLK(a.c_right, 3);                                     // #clip_right
        c->r[A7] = mov(c, c->r[A14]);
        c->r[A7] = gsp_subxy(c, c->r[A7], c->r[A10]);
        if (!c->c) {                                                // jryn #no_top_clip
            R_top:
            LEAF_BLK(a.top, 3);
            c->r[A3] = movy(c->r[A3], c->r[A7]);
            c->z = !((c->r[A12] >> B_ZEROCOMP) & 1);
            if (c->z) {
                R_top_y:
                LEAF_BLK(a.top_y, 1);
                c->r[A10] = movy(c->r[A10], c->r[A14]);
            }
        }
        R_no_top:
        LEAF_BLK(a.no_top, 1);                                      // #no_top_clip
        if (!c->v) {                                                // jrxn #no_left_clip
            R_left:
            LEAF_BLK(a.left, 3);
            c->r[A3] = movx(c->r[A3], c->r[A7]);
            c->z = !((c->r[A12] >> B_ZEROCOMP) & 1);
            if (c->z) {
                R_left_x:
                LEAF_BLK(a.left_x, 1);
                c->r[A10] = movx(c->r[A10], c->r[A14]);
            }
        }
        R_no_left:
        LEAF_BLK(a.no_left, 3);                                     // #no_left_clip
        c->r[B0] = mov(c, c->r[A2]);
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A3], 0);
        if (!c->z) {
            hit(p_ol_clip);
            R_clipped:
            LEAF_BLK(a.clipped, 3);
            c->r[A6] = mov(c, c->r[A9]);
            c->r[A9] = gsp_subxy(c, c->r[A9], c->r[A2]);
            if (c->n ^ c->v) {                                      // jrxle
                hit(p_ol_out);
                goto nxt;
            }
            R_yle:
            LEAF_BLK(a.yle, 1);
            if (c->c || c->z) {                                     // jryle
                hit(p_ol_out);
                goto nxt;
            }
            R_zc:
            LEAF_BLK(a.zc, 2);
            c->z = !((c->r[A12] >> B_ZEROCOMP) & 1);
            if (!c->z) {
                hit(p_ol_zc);
                R_zc_restore:
                LEAF_BLK(a.zc_restore, 2);
                c->r[A9] = mov(c, c->r[A6]);                        // jruc #noclip
            } else {
                R_nozc:
                LEAF_BLK(a.nozc, 4);                                // #nozc
                c->r[A1] = 0;
                c->z = 1;
                c->r[A1] = movx(c->r[A1], c->r[A2]);
                c->r[A1] = mov(c, c->r[A1]);
                if (!c->z) {
                    R_narrow:
                    LEAF_BLK(a.narrow, 3);
                    c->r[A1] = movx(c->r[A1], c->r[A9]);
                    c->r[A1] = gsp_sub(c, c->r[A1], 8, 0);
                    if (is_le(c)) {
                        hit(p_ol_narrow);
                        goto nxt;
                    }
                }
                hit(p_ol_skip);
                R_no_x_clip:
                LEAF_BLK(a.no_x_clip, 4);                           // #no_x_clip
                c->r[A9] = movx(c->r[A9], c->r[A6]);
                c->r[A1] = movx(c->r[A1], c->r[A3]);
                c->z = !((c->r[A12] >> B_FLIPH) & 1);
                if (!c->z) {
                    R_xflip:
                    LEAF_BLK(a.xflip, 4);
                    c->r[A10] = gsp_subxy(c, c->r[A10], c->r[A1]);
                    c->r[A1] = mov(c, c->r[B0]);
                    c->r[A1] = gsp_zext(c->r[A1], c->fs[0]);        // zext a1
                    c->z = c->r[A1] == 0;
                    c->r[A10] = gsp_subxy(c, c->r[A10], c->r[A1]);
                }
                if (a.bg) {
                    R_no_x_flip:
                    LEAF_BLK(a.no_x_flip, 2);                       // #no_x_flip: vertically flipped?
                    c->z = !((c->r[A12] >> B_FLIPV) & 1);
                    if (!c->z) {
                        hit(p_bg_vflip);
                        R_yflip:
                        LEAF_BLK(a.yflip, 1);
                        c->r[A3] = mov(c, c->r[B0]);                // the bottom clip
                    }
                }
                R_srl:
                LEAF_BLK(a.srl, 2);
                c->r[A3] = gsp_srl(c, c->r[A3], 16);
                if (!c->z) {
                    R_mpy:
                    LEAF_BLK(a.mpy, 2);
                    c->r[A6] = gsp_zext(c->r[A6], c->fs[0]);
                    c->z = c->r[A6] == 0;
                    gsp_mpyu(c, A6, A3);
                }
                R_t0:
                LEAF_BLK(a.t0, 5);                                  // #t0
                c->r[A3] = gsp_add(c, c->r[A3], c->r[A1], 0);
                c->r[A1] = mov(c, c->r[A12]);
                c->r[A1] = gsp_sll(c, c->r[A1], 17);
                c->r[A1] = gsp_srl(c, c->r[A1], 29);                // pixel size
                if (c->z) {
                    R_mov8:
                    LEAF_BLK(a.mov8, 1);
                    c->r[A1] = 8;                                   // movk
                }
                R_not8:
                LEAF_BLK(a.not8, 4);                                // #not8
                gsp_mpys(c, A1, A3);
                c->r[A11] = gsp_add(c, c->r[A11], c->r[A3], 0);
                c->r[A2] = gsp_sll(c, c->r[A2], 16);
                c->r[A12] = gsp_addxy(c, c->r[A12], c->r[A2]);
            }
        }
        R_noclip:
        LEAF_BLK(a.noclip, 2);                                      // #noclip
        c->z = !((c->r[A12] >> B_FLIPH) & 1);
        if (!c->z) {
            R_wflip:
            LEAF_BLK(a.wflip, 4);
            c->r[A1] = movx(c->r[A1], c->r[A9]);
            c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
            c->r[A1] = gsp_zext(c->r[A1], c->fs[0]);                // zext a1
            c->z = c->r[A1] == 0;
            c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
        }
        if (a.bg) {
            R_b300:
            LEAF_BLK(a.b300, 2);                                    // #300
            c->z = !((c->r[A12] >> B_FLIPV) & 1);
            if (!c->z) {
                hit(p_bg_vflip);
                R_hflip:
                LEAF_BLK(a.hflip, 5);
                c->r[A1] = mov(c, c->r[A9]);
                c->r[A1] = gsp_srl(c, c->r[A1], 16);
                c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
                c->r[A1] = gsp_sll(c, c->r[A1], 16);
                c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
            }
            R_queue_bg:
            LEAF_BLK(a.queue, 6);                                   // #400
        } else {
            R_queue_obj:
            LEAF_BLK(a.queue, 6);                                   // #300
        }
        c->r[A1] = mov(c, c->r[B2]);
        c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
        c->r[A12] = gsp_rl(c, c->r[A12], 16);
        for (int r : {A5, A8, A9, A10, A11, A12}) {                 // mmtm a4,a5,a8,a9,a10,a11,a12: queue it
            c->r[A4] -= 32;
            gsp_wr(c, c->r[A4], 32, c->r[r]);
        }
        c->r[B13] = gsp_add(c, c->r[B13], 1, 0);
        if (is_gt(c)) {
            hit(p_ol_busy);
            goto nxt;
        }
        R_start:
        LEAF_BLK(a.start, 7);
        c->st_rest &= ~GSP_ST_IE;                                   // dint
        c->fs[0] = 1;                                               // setf 1,0,0
        c->fe[0] = 0;
        c->r[A1] = 1;                                               // movk
        gsp_st(c, INTENB1, 0, c->r[A1]);                            // X1E on
        c->fs[0] = 16;                                              // setf 16,1,0
        c->fe[0] = 1;
        c->r[B0] = mov_ld(c, c->r[B11], 0);
        if (!c->n) {
            R_idle2:
            LEAF_BLK(a.idle2, 2);
            c->r[B13] = mov(c, c->r[B13]);
            if (!c->n) {
                hit(p_ol_start);
                R_trap:
                LEAF_BLK(a.trap, 1);
                if (!dma_trap(c, blk, a.dmaok)) return false;       // the DMA interrupt, then RETI to #dmaok
            }
        }
    dmaok:
        LEAF_BLK(a.dmaok, 1);                                       // #dmaok
        c->st_rest |= GSP_ST_IE;                                    // eint
    nxt:
        LEAF_BLK(a.nxt, 2);                                         // #nxt
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        if (c->z) break;
    }
    LEAF_BLK(a.rets, 1);
    leaf_rets(c);
    return true;
}

bool dma_objlst2d(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(OBJ2D.entry, 1);                                       // jruc #nxt
    return objlst(c, blk, OBJ2D, 0);
}
bool objlst_dmaok(gsp_t *c, Blocks &blk) { return objlst(c, blk, OBJ2D, OBJ2D.dmaok); }
template <bool BG, uint32_t AT>
bool objlst_block(gsp_t *c, Blocks &blk)
{
    return objlst(c, blk, BG ? BGND : OBJ2D, AT);
}
bool dma_background(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BGND.entry, 2);
    c->r[A5] = mov(c, 0x01000100u);                                 // movi [100h,100h],a5; jruc #nxt
    return objlst(c, blk, BGND, 0);
}
bool background_dmaok(gsp_t *c, Blocks &blk) { return objlst(c, blk, BGND, BGND.dmaok); }


// ---- DISPLAY (called by DIRQ) and vel_add -------------------------------------------------------------------------
// DISPLAY: the page and DMA window, the world's top-left, the screen window (+ TOP_LEFT / BOT_RIGHT), the background
// and object lists onto the DMA queue, WHICH_SCREEN's routine (`call a0`: the original's or native), the manual DMA
// queue (QDMAN) copied to the end of the queue, and - not halted - vel_add (every object's velocities into its
// position). Native continuations at the returns of its calls.
namespace disp {
constexpr uint32_t DISPLAY = 0xFF801210u, AFTER_BG = 0xFF801750u, AFTER_OBJ = 0xFF8017D0u, DOFF = 0xFF801810u,
                   NOMAN = 0xFF801A30u, NOVEL = 0xFF801AC0u, VEL_ADD = 0xFF801CA0u, VEL_LP = 0xFF801C00u;
constexpr uint32_t DISPLAYON = 0x0105C140u, SPECIAL_SCREEN = 0x01164380u, DPAGE = 0x010001D0u,
                   PAGE_ADDR = 0x010000D0u, DMAQ_TOP = 0x0104AF70u, DMACTRL = 0x01A00010u, DMAREGS = 0x01A000C0u,
                   WORLDTLX = 0x01000130u, SCRNLR = 0x010001B0u, SCRNTL = 0x01000190u, TOP_LEFT = 0x01164110u,
                   BOT_RIGHT = 0x01164130u, BAKLST = 0x010000A0u, OBJLST = 0x01000060u, PRESENT_POS = 0x010000C0u,
                   WHICH_SCREEN = 0x011640F0u, DMAQCUR = 0x01000210u, DMAQ_END = 0x0105B5F0u, HALT = 0x010F27F0u;
constexpr uint32_t PAGE1 = 0x01000038u, WIN1 = 0x01FD0100u, PAGE0 = 0x00000038u, WIN0 = 0x00FD0000u, OXVEL = 0x20;
constexpr int B3 = 19, B6 = 22;
Probe p_d("DISPLAY"), p_d_off("DISPLAY: display off"), p_d_special("DISPLAY: special screen (page 1)"),
    p_d_page1("DISPLAY: page 1"), p_d_man("DISPLAY: manual DMA queue copied"), p_d_man_start("DISPLAY: manual DMA: trap 1"),
    p_d_halt("DISPLAY: halted: no velocities");
Probe p_va("vel_add: an object");
enum class At { Start, AfterBg, AfterObj, Doff, Noman };
}  // namespace disp

// vel_add: a0 = object list: X/Y/Z += their velocities. Also from #lp (the time slice ended inside the loop).
bool vel_add_at(gsp_t *c, Blocks &blk, bool at_lp)
{
    using namespace disp;
    if (at_lp) goto lp;
    for (;;) {
        LEAF_BLK(VEL_ADD, 2);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        if (c->z) break;
    lp:
        hit(p_va);
        LEAF_BLK(VEL_LP, 9);                                        // #lp
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A1] = gsp_add(c, c->r[A1], OXVEL, 0);
        for (int r : {A7, A6, A5, A4, A3, A2}) {                    // mmfm a1,a2,a3,a4,a5,a6,a7
            c->r[r] = gsp_rd(c, c->r[A1], 32);
            c->r[A1] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A5], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A2]);
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A6], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A3]);
        c->r[A4] = gsp_add(c, c->r[A4], c->r[A7], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A4]);
    }
    LEAF_BLK(0xFF801CC0u, 1);
    leaf_rets(c);
    return true;
}
bool vel_add(gsp_t *c, Blocks &blk) { return vel_add_at(c, blk, false); }
bool vel_add_lp(gsp_t *c, Blocks &blk) { return vel_add_at(c, blk, true); }

bool display_at(gsp_t *c, Blocks &blk, disp::At at)
{
    using namespace disp;
    switch (at) {
    case At::Start: break;
    case At::AfterBg: goto after_bg;
    case At::AfterObj: goto after_obj;
    case At::Doff: goto doff;
    case At::Noman: goto noman;
    }
    hit(p_d);
    LEAF_BLK(DISPLAY, 2);
    c->r[A0] = mov_ld(c, DISPLAYON, 0);
    if (c->z) {
        hit(p_d_off);
        goto novel;
    }
    LEAF_BLK(0xFF801260u, 5);
    c->r[B11] = mov(c, DMACTRL);
    c->r[B2] = mov(c, PAGE1);
    c->r[B3] = mov(c, WIN1);
    c->r[A1] = mov_ld(c, SPECIAL_SCREEN, 0);
    if (!c->z) {
        hit(p_d_special);
    } else {
        LEAF_BLK(0xFF801330u, 4);
        c->r[B2] = mov(c, PAGE0);
        c->r[B3] = mov(c, WIN0);
        c->r[A1] = mov_ld(c, DPAGE, 0);
        if (c->z) {
            hit(p_d_page1);
            LEAF_BLK(0xFF8013C0u, 2);
            c->r[B2] = mov(c, PAGE1);
            c->r[B3] = mov(c, WIN1);
        }
    }
    LEAF_BLK(0xFF801420u, 29);                                      // #p1
    gsp_st(c, PAGE_ADDR, 1, c->r[B2]);
    c->r[A4] = mov(c, DMAQ_TOP);
    c->r[B13] = 0;
    c->z = 1;
    gsp_st(c, c->r[B11], 0, c->r[B13]);                             // kill DMA
    gsp_st(c, c->r[B11], 0, c->r[B13]);
    c->r[B12] = mov(c, DMAREGS);
    c->r[B13] = gsp_sub(c, c->r[B13], 1, 0);
    c->r[B14] = mov(c, c->r[A4]);
    c->r[B0] = 0x20;                                                // movk BIT5 (DMAWIN bottom:top)
    gsp_st(c, c->r[B12] + 0x30, 0, c->r[B0]);
    gsp_st(c, c->r[B12], 1, c->r[B3]);
    c->r[B0] = mov(c, WORLDTLX);
    c->r[B3] = mov_ld(c, c->r[B0], 1);
    c->r[B0] += c->fs[1];
    c->r[B4] = mov_ld(c, c->r[B0], 1);
    c->r[B0] += c->fs[1];
    c->r[B3] = gsp_srl(c, c->r[B3], 16);
    c->r[B4] = movx(c->r[B4], c->r[B3]);
    gsp_st(c, c->r[B0], 1, c->r[B4]);
    c->r[B5] = mov(c, OFLAGS);
    c->r[B6] = mov(c, c->r[B4]);
    c->r[B6] = gsp_add(c, c->r[B6], 200, 0);
    c->r[B6] = gsp_sll(c, c->r[B6], 16);
    c->r[A13] = mov_ld(c, SCRNLR, 1);
    c->r[A14] = mov_ld(c, SCRNTL, 1);
    c->r[A0] = mov_ld(c, TOP_LEFT, 1);
    c->r[A14] = gsp_addxy(c, c->r[A14], c->r[A0]);
    c->r[A0] = mov_ld(c, BOT_RIGHT, 1);
    c->r[A13] = gsp_addxy(c, c->r[A13], c->r[A0]);
    c->r[A0] = mov(c, BAKLST);
    if (!call_leaf(c, AFTER_BG, dma_background)) return false;
after_bg:
    LEAF_BLK(AFTER_BG, 3);
    gsp_st(c, PRESENT_POS, 0, c->r[B13]);
    c->r[A0] = mov(c, OBJLST);
    if (!call_leaf(c, AFTER_OBJ, dma_objlst2d)) return false;
after_obj:
    LEAF_BLK(AFTER_OBJ, 2);
    c->r[A0] = mov_ld(c, WHICH_SCREEN, 1);
    call_original(c, c->r[A0], DOFF);                               // call a0 -> #doff
    return false;
doff:
    LEAF_BLK(DOFF, 4);                                              // #doff: the manual DMA queue
    c->r[A2] = mov_ld(c, DMAQCUR, 1);
    c->r[A1] = mov(c, DMAQ_END);
    gsp_sub(c, c->r[A2], c->r[A1], 0);
    if (c->c) {                                                     // jrhs #noman: not empty
        hit(p_d_man);
        LEAF_BLK(0xFF801890u, 2);
        gsp_st(c, DMAQCUR, 1, c->r[A1]);
        c->r[A5] = mov(c, c->r[B2]);
        do {
            LEAF_BLK(0xFF8018D0u, 11);                              // #lp: copy to the end of the queue
            for (int k = 0; k < 6; k++) {
                c->r[A1] -= c->fs[1];
                uint32_t t = gsp_ld(c, c->r[A1], 1);
                if (k == 3) {                                       // move -*a1,a0,L / addxy a5,a0 (+page y)
                    c->r[A0] = mov(c, t);
                    c->r[A0] = gsp_addxy(c, c->r[A0], c->r[A5]);
                    t = c->r[A0];
                }
                c->r[A4] -= c->fs[1];
                gsp_st(c, c->r[A4], 1, t);
            }
            c->r[B13] = gsp_add(c, c->r[B13], 1, 0);
            gsp_sub(c, c->r[A1], c->r[A2], 0);
        } while (!c->c && !c->z);                                   // jrhi #lp
        LEAF_BLK(0xFF801980u, 2);
        c->r[B0] = mov_ld(c, c->r[B11], 0);
        if (!c->n) {
            LEAF_BLK(0xFF8019A0u, 2);
            c->r[B13] = mov(c, c->r[B13]);
            if (!c->n) {
                hit(p_d_man_start);
                LEAF_BLK(0xFF8019C0u, 5);
                c->fs[0] = 1;                                       // setf 1,0,0
                c->fe[0] = 0;
                c->r[A1] = 1;                                       // movk
                gsp_st(c, INTENB1, 0, c->r[A1]);
                c->fs[0] = 16;                                      // setf 16,1,0
                c->fe[0] = 1;
                if (!dma_trap(c, blk, NOMAN)) return false;
            }
        }
    }
noman:
    LEAF_BLK(NOMAN, 2);                                             // #noman
    c->r[A0] = mov_ld(c, HALT, 0);
    if (!c->z) {
        hit(p_d_halt);
        goto novel;
    }
    LEAF_BLK(0xFF801A70u, 2);
    c->r[A0] = mov(c, OBJLST);
    if (!call_leaf(c, NOVEL, vel_add)) return false;
novel:
    LEAF_BLK(NOVEL, 1);                                             // #novel / #x
    leaf_rets(c);
    return true;
}

template <disp::At A>
bool display_entry(gsp_t *c, Blocks &blk)
{
    return display_at(c, blk, A);
}

}  // namespace

namespace {
// DELOBJ (a0) / DELOBJA8 (a8): the object off OBJLST onto OFREE (its x cleared). Not on the list: the original's
// delerr.
constexpr uint32_t DELOBJA8 = 0xFF803650u, DELOBJ = 0xFF803660u, DELERR = 0xFF8037A0u, OBJLST_A = 0x01000060u,
                   OFREE_A = 0x01000080u;
Probe p_del("DELOBJ: an object deleted"), p_del_err("DELOBJ: not on the list (the original)");
bool delobj_body(gsp_t *c, Blocks &blk)
{
    hit(p_del);
    LEAF_BLK(DELOBJ, 1);
    c->r[A14] = mov(c, OBJLST_A);
    for (;;) {
        LEAF_BLK(0xFF803690u, 3);                                   // #lp
        c->r[A1] = mov(c, c->r[A14]);
        c->r[A14] = mov_ld(c, c->r[A14], 1);
        if (c->z) {
            hit(p_del_err);
            continue_original(c, DELERR);
            return false;
        }
        LEAF_BLK(0xFF8036C0u, 2);
        gsp_sub(c, c->r[A0], c->r[A14], 0);
        if (c->z) break;
    }
    LEAF_BLK(0xFF8036E0u, 6);
    gsp_st(c, c->r[A1], 1, gsp_ld(c, c->r[A0], 1));                // unlink
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, c->r[A0] + 0x90, 0, c->r[A1]);                        // OXPOS
    gsp_st(c, c->r[A0], 1, gsp_ld(c, OFREE_A, 1));
    c->r[A0] += c->fs[1];
    c->r[A0] = gsp_sub(c, c->r[A0], 32, 0);
    gsp_st(c, OFREE_A, 1, c->r[A0]);
    LEAF_BLK(0xFF803790u, 1);
    leaf_rets(c);
    return true;
}
bool delobja8(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(DELOBJA8, 1);
    c->r[A0] = mov(c, c->r[A8]);
    return delobj_body(c, blk);
}
}  // namespace

// UTIL.ASM dpageflip_off: page flipping and erasing off (dpageflip 0, dpage -1) and page 0 shown - on the engine's
// screen, and in the display start register the game's code still reads back.
Probe p_dpf_off("dpageflip_off: page 0 shown");
bool dpageflip_off(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF810290u, 7);
    hit(p_dpf_off);
    c->r[A0] = 0;                                                   // clr
    c->z = 1;
    gsp_st(c, 0x0105C240u, 0, c->r[A0]);                            // dpageflip
    c->r[A0] = ~c->r[A0];                                           // not
    c->z = c->r[A0] == 0;
    gsp_st(c, 0x010001D0u, 0, c->r[A0]);                            // dpage
    c->r[A0] = mov(c, 0xFFFFFFFCu);                                 // movi -4: page 0
    gsp_st(c, 0xC0000090u, 0, c->r[A0]);                            // DPYSTRT
    if (video::Screen *scr = screen()) scr->show(static_cast<uint16_t>(c->r[A0]));
    leaf_rets(c);
    return true;
}

bool register_display(const SymbolLookup &sym, std::string &error)
{
    if (sym("dma_objlst2d") != OBJ2D.entry || sym("__blk199#dmaok") != OBJ2D.dmaok || sym("do_shadows") != DO_SHADOWS ||
        sym("dma_background") != BGND.entry || sym("__blk205#dmaok") != BGND.dmaok) {
        error = "DISPLAY.ASM is not laid out as expected (dma_objlst2d / #dmaok)";
        return false;
    }
    const std::pair<const char *, uint32_t> vars[] = {
        {"DISPLAYON", disp::DISPLAYON}, {"special_screen", disp::SPECIAL_SCREEN}, {"dpage", disp::DPAGE},
        {"page_addr", disp::PAGE_ADDR}, {"WORLDTLX", disp::WORLDTLX}, {"SCRNLR", disp::SCRNLR},
        {"SCRNTL", disp::SCRNTL}, {"TOP_LEFT", disp::TOP_LEFT}, {"BOT_RIGHT", disp::BOT_RIGHT},
        {"BAKLST", disp::BAKLST}, {"OBJLST", disp::OBJLST}, {"present_pos", disp::PRESENT_POS},
        {"WHICH_SCREEN", disp::WHICH_SCREEN}, {"DMAQCUR", disp::DMAQCUR}, {"HALT", disp::HALT},
        {"DISPLAY", disp::DISPLAY}, {"vel_add", disp::VEL_ADD}};
    for (const auto &[name, addr] : vars)
        if (sym(name) != addr) {
            error = std::string("DISPLAY: ") + name + " is not where display.cpp expects it";
            return false;
        }
    if (!gsp_native_register(0xFF800130u, 1, leaf_entry<dma_irq_done>, "dma_irq@#done")) {
        error = "cannot register native dma_irq #done";
        return false;
    }
    if (!register_leaves(sym, error, {{"dpageflip_off", 0xFF810290u, leaf_entry<dpageflip_off>}}))
        return false;
    if (!register_leaves(sym, error, {{"dma_irq", DMA_IRQ, leaf_entry<dma_irq>},
                                      {"DISPLAY", disp::DISPLAY, leaf_entry<display_entry<disp::At::Start>>},
                                      {"vel_add", disp::VEL_ADD, leaf_entry<vel_add>},
                                      {"DELOBJ", DELOBJ, leaf_entry<delobj_body>},
                                      {"DELOBJA8", DELOBJA8, leaf_entry<delobja8>},
                                      {"dma_objlst2d", OBJ2D.entry, leaf_entry<dma_objlst2d>},
                                      {"dma_background", BGND.entry, leaf_entry<dma_background>}}))
        return false;
    if (!gsp_native_register(OBJ2D.dmaok, 1, leaf_entry<objlst_dmaok>, "dma_objlst2d@#dmaok (after the DMA interrupt)") ||
        !gsp_native_register(BGND.dmaok, 1, leaf_entry<background_dmaok>, "dma_background@#dmaok (after the DMA interrupt)") ||
        !gsp_native_register(disp::AFTER_BG, 1, leaf_entry<display_entry<disp::At::AfterBg>>, "DISPLAY@after dma_background") ||
        !gsp_native_register(disp::AFTER_OBJ, 1, leaf_entry<display_entry<disp::At::AfterObj>>, "DISPLAY@after dma_objlst2d") ||
        !gsp_native_register(disp::DOFF, 1, leaf_entry<display_entry<disp::At::Doff>>, "DISPLAY@#doff (after WHICH_SCREEN)") ||
        !gsp_native_register(disp::NOMAN, 1, leaf_entry<display_entry<disp::At::Noman>>, "DISPLAY@#noman (after trap 1)") ||
        !gsp_native_register(disp::VEL_LP, 1, leaf_entry<vel_add_lp>, "vel_add@#lp")) {
        error = "cannot register native dma_objlst2d@#dmaok";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> blocks[] = {
        {0xFF800300u, leaf_entry<objlst_block<false, 0xFF800300u>>},
        {0xFF800340u, leaf_entry<objlst_block<false, 0xFF800340u>>},
        {0xFF800420u, leaf_entry<objlst_block<false, 0xFF800420u>>},
        {0xFF800440u, leaf_entry<objlst_block<false, 0xFF800440u>>},
        {0xFF800460u, leaf_entry<objlst_block<false, 0xFF800460u>>},
        {0xFF8004A0u, leaf_entry<objlst_block<false, 0xFF8004A0u>>},
        {0xFF8004F0u, leaf_entry<objlst_block<false, 0xFF8004F0u>>},
        {0xFF800500u, leaf_entry<objlst_block<false, 0xFF800500u>>},
        {0xFF800550u, leaf_entry<objlst_block<false, 0xFF800550u>>},
        {0xFF800560u, leaf_entry<objlst_block<false, 0xFF800560u>>},
        {0xFF800570u, leaf_entry<objlst_block<false, 0xFF800570u>>},
        {0xFF800580u, leaf_entry<objlst_block<false, 0xFF800580u>>},
        {0xFF8005B0u, leaf_entry<objlst_block<false, 0xFF8005B0u>>},
        {0xFF8005E0u, leaf_entry<objlst_block<false, 0xFF8005E0u>>},
        {0xFF8005F0u, leaf_entry<objlst_block<false, 0xFF8005F0u>>},
        {0xFF800600u, leaf_entry<objlst_block<false, 0xFF800600u>>},
        {0xFF800630u, leaf_entry<objlst_block<false, 0xFF800630u>>},
        {0xFF800640u, leaf_entry<objlst_block<false, 0xFF800640u>>},
        {0xFF800670u, leaf_entry<objlst_block<false, 0xFF800670u>>},
        {0xFF8006A0u, leaf_entry<objlst_block<false, 0xFF8006A0u>>},
        {0xFF8006B0u, leaf_entry<objlst_block<false, 0xFF8006B0u>>},
        {0xFF8006D0u, leaf_entry<objlst_block<false, 0xFF8006D0u>>},
        {0xFF8006F0u, leaf_entry<objlst_block<false, 0xFF8006F0u>>},
        {0xFF800730u, leaf_entry<objlst_block<false, 0xFF800730u>>},
        {0xFF800760u, leaf_entry<objlst_block<false, 0xFF800760u>>},
        {0xFF8007A0u, leaf_entry<objlst_block<false, 0xFF8007A0u>>},
        {0xFF8007E0u, leaf_entry<objlst_block<false, 0xFF8007E0u>>},
        {0xFF800800u, leaf_entry<objlst_block<false, 0xFF800800u>>},
        {0xFF800820u, leaf_entry<objlst_block<false, 0xFF800820u>>},
        {0xFF800870u, leaf_entry<objlst_block<false, 0xFF800870u>>},
        {0xFF800880u, leaf_entry<objlst_block<false, 0xFF800880u>>},
        {0xFF8008C0u, leaf_entry<objlst_block<false, 0xFF8008C0u>>},
        {0xFF8008E0u, leaf_entry<objlst_block<false, 0xFF8008E0u>>},
        {0xFF800920u, leaf_entry<objlst_block<false, 0xFF800920u>>},
        {0xFF800990u, leaf_entry<objlst_block<false, 0xFF800990u>>},
        {0xFF800A20u, leaf_entry<objlst_block<false, 0xFF800A20u>>},
        {0xFF800A40u, leaf_entry<objlst_block<false, 0xFF800A40u>>},
        {0xFF800A60u, leaf_entry<objlst_block<false, 0xFF800A60u>>},
        {0xFF800B00u, leaf_entry<objlst_block<true, 0xFF800B00u>>},
        {0xFF800BC0u, leaf_entry<objlst_block<true, 0xFF800BC0u>>},
        {0xFF800BE0u, leaf_entry<objlst_block<true, 0xFF800BE0u>>},
        {0xFF800C30u, leaf_entry<objlst_block<true, 0xFF800C30u>>},
        {0xFF800C40u, leaf_entry<objlst_block<true, 0xFF800C40u>>},
        {0xFF800C50u, leaf_entry<objlst_block<true, 0xFF800C50u>>},
        {0xFF800C60u, leaf_entry<objlst_block<true, 0xFF800C60u>>},
        {0xFF800C90u, leaf_entry<objlst_block<true, 0xFF800C90u>>},
        {0xFF800CC0u, leaf_entry<objlst_block<true, 0xFF800CC0u>>},
        {0xFF800CD0u, leaf_entry<objlst_block<true, 0xFF800CD0u>>},
        {0xFF800CE0u, leaf_entry<objlst_block<true, 0xFF800CE0u>>},
        {0xFF800D10u, leaf_entry<objlst_block<true, 0xFF800D10u>>},
        {0xFF800D20u, leaf_entry<objlst_block<true, 0xFF800D20u>>},
        {0xFF800D50u, leaf_entry<objlst_block<true, 0xFF800D50u>>},
        {0xFF800D80u, leaf_entry<objlst_block<true, 0xFF800D80u>>},
        {0xFF800D90u, leaf_entry<objlst_block<true, 0xFF800D90u>>},
        {0xFF800DB0u, leaf_entry<objlst_block<true, 0xFF800DB0u>>},
        {0xFF800DD0u, leaf_entry<objlst_block<true, 0xFF800DD0u>>},
        {0xFF800E10u, leaf_entry<objlst_block<true, 0xFF800E10u>>},
        {0xFF800E40u, leaf_entry<objlst_block<true, 0xFF800E40u>>},
        {0xFF800E80u, leaf_entry<objlst_block<true, 0xFF800E80u>>},
        {0xFF800EC0u, leaf_entry<objlst_block<true, 0xFF800EC0u>>},
        {0xFF800EE0u, leaf_entry<objlst_block<true, 0xFF800EE0u>>},
        {0xFF800EF0u, leaf_entry<objlst_block<true, 0xFF800EF0u>>},
        {0xFF800F10u, leaf_entry<objlst_block<true, 0xFF800F10u>>},
        {0xFF800F30u, leaf_entry<objlst_block<true, 0xFF800F30u>>},
        {0xFF800F80u, leaf_entry<objlst_block<true, 0xFF800F80u>>},
        {0xFF800F90u, leaf_entry<objlst_block<true, 0xFF800F90u>>},
        {0xFF800FD0u, leaf_entry<objlst_block<true, 0xFF800FD0u>>},
        {0xFF800FF0u, leaf_entry<objlst_block<true, 0xFF800FF0u>>},
        {0xFF801030u, leaf_entry<objlst_block<true, 0xFF801030u>>},
        {0xFF801050u, leaf_entry<objlst_block<true, 0xFF801050u>>},
        {0xFF8010A0u, leaf_entry<objlst_block<true, 0xFF8010A0u>>},
        {0xFF801110u, leaf_entry<objlst_block<true, 0xFF801110u>>},
        {0xFF8011A0u, leaf_entry<objlst_block<true, 0xFF8011A0u>>},
        {0xFF8011C0u, leaf_entry<objlst_block<true, 0xFF8011C0u>>},
        {0xFF8011E0u, leaf_entry<objlst_block<true, 0xFF8011E0u>>},
    };
    for (const auto &[addr, fn] : blocks)
        if (!gsp_native_register(addr, 1, fn, "dma_objlst2d / dma_background (a block: back from an interrupt)")) {
            error = "cannot register native DMA queue loop blocks";
            return false;
        }
    return true;
}

}  // namespace wwf::native
