// MAIN.ASM DIRQ: the display interrupt (once a frame).
//  - all registers saved; the interrupt acknowledged and re-enabled (interrupts on: the DMA one can come inside);
//  - ROLLING_COUNT; DPYCTL set for the frame and back; a pixt at line 510 (the shift register restart);
//    switch_stack (the original's);
//  - not drawing yet: a DMA queue still running (b13 >= 0) on a game screen waits for it (a while, then stops it);
//    with page flipping, the pages swap (DPYSTRT / DPYADR), the DMA is waited for, the hidden page erased (fill);
//    then the palettes go out (pal_transfer) and the frame is built (DISPLAY, interrupts on);
//  - 60 Hz: the real-time clock (_aquire_time / _get_time / _AlarmClock: the original's), the switches read
//    (switches_cur / _old / _down / _up), dirqtimer, the C_FLAGS counters; every 8th time: a stuck main loop
//    (dirqtimer >= 400: init_prog), the coin counters, the watchdog, dma_bog;
//  - registers back, RETI.
// Calls into the original return to native continuations; the wait loops are entries of their own.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg {
    A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP,
    B0, B1, B2, B3, B4, B5, B6, B7, B8, B9, B10, B11, B12, B13, B14
};

constexpr uint32_t DIRQ = 0xFF80AEB0u, R_SWSTACK = 0xFF80B0C0u, DQWAIT = 0xFF80B180u, DI50 = 0xFF80B240u,
                   DWAIT = 0xFF80B470u, R_PALT = 0xFF80B6F0u, R_DISPLAY = 0xFF80B800u, HZ60 = 0xFF80B850u,
                   R_AQUIRE = 0xFF80B9A0u, R_GETTIME = 0xFF80B9E0u, NO_GT = 0xFF80BA50u, DIRQX = 0xFF80C550u;
constexpr uint32_t SWITCH_STACK = 0xFF80C600u, PAL_TRANSFER = 0xFF8155C0u, DISPLAY_A = 0xFF801210u,
                   AQUIRE_TIME = 0xFF921F20u, GET_TIME = 0xFF922150u, ALARM_CLOCK = 0xFF808830u,
                   INIT_PROG = 0xFF81CA50u;
constexpr uint32_t INTPEND_DIP = 0xC000012Au, INTENB_DIP = 0xC000011Au, ROLLING_COUNT = 0x0105C440u,
                   DPYCTL = 0xC0000080u, DMACTRL = 0x01A00010u, GAMSTATE = 0x010F27E0u, DIRQDRAW = 0x0105C270u,
                   DIRQTIMER = 0x0105C250u, DPAGEFLIP = 0x0105C240u, DPAGE = 0x010001D0u, DPYSTRT = 0xC0000090u,
                   DPYADR = 0xC00001E0u, CONTROL = 0xC00000B0u, PSIZE = 0xC0000150u, IRQSKYE = 0x0105C230u,
                   ERASELOC = 0x01880000u, CLK_RD = 0x0105C190u, TSECONDS = 0x011630E0u, FSWITCH = 0x0105C2C0u,
                   SWITCH_ADDR = 0x010F2150u, COIN_ADDR = 0x010F2130u, SWITCH2_ADDR = 0x010F2170u,
                   DIPSWITCH_ADDR = 0x010F21B0u, SWITCHES_CUR = 0x0105C340u, SWITCHES_OLD = 0x0105C300u,
                   SWITCHES_DOWN = 0x0105C3C0u, SWITCHES_UP = 0x0105C380u, C_FLAGS = 0x01162A00u,
                   DIRQCNT = 0x0105C260u, C_FRAC = 0x011629F0u, COINCNTR = 0x01162AA0u,
                   COIN_COUNTER_ADDR = 0x010F2210u, WATCHDOG_ADDR = 0x010F2190u, VCOUNT = 0xC00001D0u,
                   DMA_BOG = 0x0105C1D0u;

Probe p_d_erase_engine("DIRQ: the hidden page erased by the engine");
Probe p_dirq("DIRQ"), p_d_drawing("DIRQ: still drawing"), p_d_qwait("DIRQ: waiting for the DMA queue"),
    p_d_qstop("DIRQ: DMA queue stopped"), p_d_flip("DIRQ: page flip"), p_d_dstop("DIRQ: DMA stopped (flip)"),
    p_d_erase("DIRQ: erase the hidden page"), p_d_draw("DIRQ: the frame (DISPLAY)"), p_d_clock("DIRQ: clock"),
    p_d_8th("DIRQ: every 8th"), p_d_coins("DIRQ: coin counters");

void save_regs(gsp_t *c)
{
    for (int r : {B0, B1, B2, B3, B4, B5, B6, B7, B11}) {
        c->r[SP] -= 32;
        gsp_wr(c, c->r[SP], 32, c->r[r]);
    }
    for (int r = A0; r <= A14; r++) {
        c->r[SP] -= 32;
        gsp_wr(c, c->r[SP], 32, c->r[r]);
    }
}
void restore_regs(gsp_t *c)
{
    for (int r = A14; r >= A0; r--) {
        c->r[r] = gsp_rd(c, c->r[SP], 32);
        c->r[SP] += 32;
    }
    for (int r : {B11, B7, B6, B5, B4, B3, B2, B1, B0}) {
        c->r[r] = gsp_rd(c, c->r[SP], 32);
        c->r[SP] += 32;
    }
}
void setf1(gsp_t *c) { c->fs[0] = 1; c->fe[0] = 0; }
void setf16(gsp_t *c) { c->fs[0] = 16; c->fe[0] = 1; }

// One half of the switches: cur -> old, the new value in, down = new & ~old, up = old & ~new.
void switch_half(gsp_t *c, uint32_t off)
{
    c->r[A2] = mov_ld(c, SWITCHES_CUR + off, 1);
    gsp_st(c, SWITCHES_OLD + off, 1, c->r[A2]);
    c->r[A1] = mov_ld(c, FSWITCH + off, 1);
    gsp_st(c, SWITCHES_CUR + off, 1, c->r[A1]);
    c->r[A0] = mov(c, c->r[A2]);
    c->r[A2] ^= c->r[A1];
    c->z = c->r[A2] == 0;
    c->r[A2] &= c->r[A1];
    c->z = c->r[A2] == 0;
    gsp_st(c, SWITCHES_DOWN + off, 1, c->r[A2]);
    c->r[A1] ^= c->r[A0];
    c->z = c->r[A1] == 0;
    c->r[A1] &= c->r[A0];
    c->z = c->r[A1] == 0;
    gsp_st(c, SWITCHES_UP + off, 1, c->r[A1]);
}

// switch_stack: the switches (coin + player, the test switch through the dip switches when GAMSTATE >= 0) read;
// the ones newly closed since the last read (by the low-active bits) pushed as bit numbers onto the switch stack.
constexpr uint32_t SWTEMP1 = 0x0105C280u, SWTEMP2 = 0x0105C2A0u, SWSTACK_P = 0x010F22C0u, SWSTACKBOT = 0x010F22E0u;
Probe p_sw_new("switch_stack: a switch newly closed"), p_sw_full("switch_stack: the stack full");
bool switch_stack(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SWITCH_STACK, 2);
    c->r[A0] = mov_ld(c, GAMSTATE, 0);
    if (!c->n) {
        LEAF_BLK(0xFF80C640u, 4);
        c->r[A1] = mov_ld(c, DIPSWITCH_ADDR, 1);
        c->r[A1] = in_word(c, kInDip, c->r[A1]);
        c->r[A1] = gsp_sll(c, c->r[A1], 4);
        c->r[A1] |= 0xFFEF;
        c->z = c->r[A1] == 0;
    }
    LEAF_BLK(0xFF80C6C0u, 17);                                      // #no_testsw_map
    c->r[A0] = mov_ld(c, COIN_ADDR, 1);
    c->r[A0] = in_word(c, kInCoins, c->r[A0]);
    c->r[A0] &= c->r[A1];
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, SWITCH_ADDR, 1);
    c->r[A1] = in_word(c, kInSwitch, c->r[A1]);
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A0] = (c->r[A0] & 0xFFFF0000u) | (c->r[A1] & 0xFFFFu);     // movx
    c->r[A0] |= 0x6600FFFFu;
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, SWITCH2_ADDR, 1);
    c->r[A1] = in_word(c, kInSwitch2, c->r[A1]);
    c->r[A1] = mov_ld(c, SWTEMP1, 1);
    c->r[A2] = mov_ld(c, SWTEMP2, 1);
    gsp_st(c, SWTEMP2, 1, c->r[A1]);
    gsp_st(c, SWTEMP1, 1, c->r[A0]);
    c->r[A2] &= c->r[A1];
    c->z = c->r[A2] == 0;
    c->r[A2] &= ~c->r[A0];                                          // andn
    c->z = c->r[A2] == 0;
    if (!c->z) {
        hit(p_sw_new);
        LEAF_BLK(0xFF80C8D0u, 1);
        c->r[A3] = mov_ld(c, SWSTACK_P, 1);
        for (;;) {
            LEAF_BLK(0xFF80C900u, 2);                               // #lp
            gsp_sub(c, c->r[A3], SWSTACKBOT, 0);
            if (c->z) {
                hit(p_sw_full);
                goto x;
            }
            LEAF_BLK(0xFF80C940u, 2);
            c->r[A2] = mov(c, c->r[A2]);
            if (c->z) goto x;
            LEAF_BLK(0xFF80C960u, 8);
            {
                const uint32_t t = c->r[A2];                        // lmo a2,a0
                if (t) {
                    int p = 31;
                    while (!(t >> p)) p--;
                    c->r[A0] = 31u - (uint32_t)p;
                    c->z = 0;
                } else {
                    c->r[A0] = 0;
                    c->z = 1;
                }
            }
            c->r[A2] = gsp_rl(c, c->r[A2], c->r[A0] & 31);
            c->r[A2] = gsp_sll(c, c->r[A2], 1);
            c->r[A1] = 31;                                          // movk
            c->r[A1] = gsp_sub(c, c->r[A1], c->r[A0], 0);
            c->r[A3] -= c->fs[0];
            gsp_st(c, c->r[A3], 0, c->r[A1]);
            c->r[A2] = gsp_rl(c, c->r[A2], c->r[A1] & 31);
            if (c->z) break;
        }
        LEAF_BLK(0xFF80C9E0u, 1);
        gsp_st(c, SWSTACK_P, 1, c->r[A3]);
    }
x:
    LEAF_BLK(0xFF80CA10u, 1);                                       // #x
    leaf_rets(c);
    return true;
}

bool dirq_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DIRQ: break;
    case R_SWSTACK: goto r_swstack;
    case DQWAIT: goto dqwait;
    case DWAIT: goto dwait;
    case R_PALT: goto r_palt;
    case R_DISPLAY: goto r_display;
    case R_AQUIRE:
        LEAF_BLK(R_AQUIRE, 1);                                      // jruc _no_gt
        goto no_gt;
    case R_GETTIME: goto r_gettime;
    case NO_GT: goto no_gt;
    default: return false;
    }
    hit(p_dirq);
    LEAF_BLK(DIRQ, 17);
    save_regs(c);
    setf1(c);
    gsp_st(c, INTPEND_DIP, 0, c->r[SP]);
    gsp_st(c, INTENB_DIP, 0, c->r[SP]);
    c->st_rest |= GSP_ST_IE;                                        // eint
    setf16(c);
    c->r[A1] = mov_ld(c, ROLLING_COUNT, 0);
    c->r[A1] = gsp_add(c, c->r[A1], 1, 0);
    gsp_st(c, ROLLING_COUNT, 0, c->r[A1]);
    c->r[A8] = mov(c, DPYCTL);
    c->r[A7] = mov_ld(c, c->r[A8], 0);
    c->r[A0] = mov(c, 0x6810);                                      // NIL|DXV|SRT|>10
    gsp_st(c, c->r[A8], 0, c->r[A0]);
    c->r[A2] = mov(c, 0x001FE000u);                                 // 510*>1000
    c->r[A2] = gsp_rd(c, c->r[A2], 8);                              // pixt *a2,a2
    if (!call_leaf(c, R_SWSTACK, switch_stack)) return false;      // callr switch_stack
r_swstack:
    LEAF_BLK(R_SWSTACK, 2);
    c->r[A0] = mov_ld(c, DIRQDRAW, 0);
    if (!c->z) {
        hit(p_d_drawing);
        goto di50;
    }
    LEAF_BLK(0xFF80B100u, 2);
    c->r[B0] = mov(c, c->r[B13]);
    if (c->n) goto chkmp;
    LEAF_BLK(0xFF80B120u, 2);
    c->r[A0] = mov_ld(c, GAMSTATE, 0);
    if (c->n) goto chkmp;
    LEAF_BLK(0xFF80B160u, 1);
    c->r[A1] = mov(c, 26000 / 4);
dqwait:
    for (;;) {
        LEAF_BLK(DQWAIT, 2);                                        // #dqwait
        gsp_sub(c, c->r[B0], c->r[B13], 0);
        if (!c->z) goto di50;
        hit(p_d_qwait);
        LEAF_BLK(0xFF80B1A0u, 1);
        if (--c->r[A1] == 0) break;                                 // dsj
    }
    hit(p_d_qstop);
    LEAF_BLK(0xFF80B1B0u, 5);
    c->r[A1] = 0;
    c->z = 1;
    gsp_st(c, DMACTRL, 0, c->r[A1]);
    gsp_st(c, DMACTRL, 0, c->r[A1]);
    c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
    c->r[B13] = mov(c, c->r[A1]);
di50:
    LEAF_BLK(DI50, 2);                                              // di50
    gsp_st(c, c->r[A8], 0, c->r[A7]);
    goto hz60;
chkmp:
    LEAF_BLK(0xFF80B260u, 2);                                       // #chkmp
    c->r[A1] = mov_ld(c, DIRQTIMER, 0);
    if (!c->z) goto di50;
    LEAF_BLK(0xFF80B2A0u, 2);
    c->r[A2] = mov_ld(c, DPAGEFLIP, 0);
    if (c->z) goto di400;
    hit(p_d_flip);
    LEAF_BLK(0xFF80B2E0u, 5);
    c->r[A0] = 4;                                                   // movk
    c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);                          // neg
    c->r[B2] = mov(c, 0x00100000u);                                 // PAGE1YO*>1000
    c->r[A1] = mov_ld(c, DPAGE, 0);
    if (c->z) {
        LEAF_BLK(0xFF80B370u, 2);
        c->r[A0] = mov(c, 0xFFFFEFFCu);                             // ->1004
        c->r[B2] = 0;
        c->z = 1;
    }
    LEAF_BLK(0xFF80B3A0u, 6);                                       // #onp1
    gsp_st(c, DPYSTRT, 0, c->r[A0]);
    gsp_st(c, DPYADR, 0, c->r[A0]);
    if (video::Screen *scr = screen()) scr->show(static_cast<uint16_t>(c->r[A0]));  // the engine shows that page
    c->r[A1] = ~c->r[A1];
    c->z = c->r[A1] == 0;
    gsp_st(c, DPAGE, 0, c->r[A1]);
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A1] = mov(c, 26000 / 8);
dwait:
    for (;;) {
        LEAF_BLK(DWAIT, 2);                                         // #dwait
        c->r[A0] = mov_ld(c, DMACTRL, 0);
        if (!c->n) break;                                           // #dmaoff
        LEAF_BLK(0xFF80B4B0u, 1);
        if (--c->r[A1] == 0) {
            hit(p_d_dstop);
            LEAF_BLK(0xFF80B4C0u, 1);
            gsp_st(c, DMACTRL, 0, c->r[A1]);
            break;
        }
    }
    LEAF_BLK(0xFF80B4F0u, 2);                                       // #dmaoff
    c->r[A2] = mov(c, c->r[A2]);
    if (!c->n) {
        hit(p_d_erase);
        LEAF_BLK(0xFF80B510u, 14);
        c->r[A9] = mov(c, CONTROL);
        c->r[A6] = mov_ld(c, c->r[A9], 0);
        c->r[A0] = 0xC;                                             // movk
        gsp_st(c, c->r[A9], 0, c->r[A0]);
        c->r[A0] = 16;                                              // movk
        gsp_st(c, PSIZE, 0, c->r[A0]);
        c->r[B3] = mov(c, 0x2000);                                  // SCRN_PTCH*2
        for (int r : {B10, B11, B12, B13, B14}) {
            c->r[SP] -= 32;
            gsp_wr(c, c->r[SP], 32, c->r[r]);
        }
        c->r[B7] = mov(c, 0x007F0001u);                             // [127,1]
        // fill l: with DPYCTL's SRT bit each write copies the erase line into whole rows - B2 the first row's
        // address, B3 the pitch (2 rows), B7 [rows:columns] - so the hidden page's rows go to pixel 0 (the engine)
        video::Screen *scr = screen();
        if (scr && (c->io[0x08] & 0x0800)) {
            hit(p_d_erase_engine);
            const uint32_t lines = c->r[B3] / 4096u;
            scr->erase_rows(static_cast<int>(c->r[B2] >> 12), static_cast<int>((c->r[B7] >> 16) * (lines ? lines : 1)));
        } else {
            gsp_fill(c, 0);
        }
        for (int r : {B14, B13, B12, B11, B10}) {
            c->r[r] = gsp_rd(c, c->r[SP], 32);
            c->r[SP] += 32;
        }
        gsp_st(c, c->r[A9], 0, c->r[A6]);
        c->r[A0] = 8;                                               // movk PXSIZE
        gsp_st(c, PSIZE, 0, c->r[A0]);
    }
di400:
    hit(p_d_draw);
    LEAF_BLK(0xFF80B6A0u, 3);                                       // #noerase / di400
    gsp_st(c, c->r[A8], 0, c->r[A7]);
    c->st_rest |= GSP_ST_IE;                                        // eint
    if (!call_leaf(c, R_PALT, pal_transfer_leaf)) return false;     // calla pal_transfer
r_palt:
    LEAF_BLK(R_PALT, 7);
    {
        const uint32_t sky = gsp_ld(c, IRQSKYE, 0);                 // the erase color: color 0 of palette 0
        if (video::Screen *scr = screen()) scr->set_color(0, static_cast<uint16_t>(sky));
        else gsp_st(c, ERASELOC, 0, sky);
    }
    c->r[A0] = 1;                                                   // movk
    gsp_st(c, DIRQDRAW, 0, c->r[A0]);
    setf1(c);
    gsp_st(c, INTENB_DIP, 0, c->r[A0]);
    setf16(c);
    call_original(c, DISPLAY_A, R_DISPLAY);                         // calla DISPLAY
    return false;
r_display:
    LEAF_BLK(R_DISPLAY, 3);
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, DIRQDRAW, 0, c->r[A0]);
hz60:
    LEAF_BLK(HZ60, 2);                                              // #60hzcode
    c->r[A2] = mov_ld(c, CLK_RD, 1);
    if (!c->n) {
        hit(p_d_clock);
        LEAF_BLK(0xFF80B890u, 4);
        c->r[A2] = gsp_add(c, c->r[A2], 1, 0);
        gsp_st(c, CLK_RD, 1, c->r[A2]);
        gsp_sub(c, c->r[A2], 1, 0);
        if (c->z) {
            LEAF_BLK(0xFF80B9B0u, 1);                               // _gt
            call_original(c, GET_TIME, R_GETTIME);
            return false;
        r_gettime:
            LEAF_BLK(R_GETTIME, 2);
            c->r[A2] = mov_ld(c, TSECONDS, 0);
            if (c->z) {
                LEAF_BLK(0xFF80BA20u, 1);
                call_original(c, ALARM_CLOCK, NO_GT);               // calla _AlarmClock
                return false;
            }
        } else {
            LEAF_BLK(0xFF80B900u, 2);
            c->r[A2] ^= 0x1B;
            c->z = c->r[A2] == 0;
            if (c->z) {
                LEAF_BLK(0xFF80B940u, 2);
                gsp_st(c, CLK_RD, 1, c->r[A2]);
                call_original(c, AQUIRE_TIME, R_AQUIRE);            // calla _aquire_time
                return false;
            }
        }
    }
no_gt:
    LEAF_BLK(NO_GT, 44);                                            // _no_gt: the switches
    c->r[A3] = mov(c, FSWITCH);
    c->r[A2] = mov_ld(c, SWITCH_ADDR, 1);
    c->r[A2] = in_word(c, kInSwitch, c->r[A2]);
    c->r[A0] = mov_ld(c, COIN_ADDR, 1);
    c->r[A0] = in_word(c, kInCoins, c->r[A0]);
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A0] = (c->r[A0] & 0xFFFF0000u) | (c->r[A2] & 0xFFFFu);     // movx
    c->r[A0] = ~c->r[A0];
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A3], 1, c->r[A0]);
    c->r[A3] += c->fs[1];
    c->r[A0] = mov_ld(c, SWITCH2_ADDR, 1);
    c->r[A0] = in_word(c, kInSwitch2, c->r[A0]);
    c->r[A1] = mov_ld(c, DIPSWITCH_ADDR, 1);
    c->r[A1] = in_word(c, kInDip, c->r[A1]);
    c->r[A1] = gsp_sll(c, c->r[A1], 16);
    c->r[A1] = (c->r[A1] & 0xFFFF0000u) | (c->r[A0] & 0xFFFFu);
    c->r[A1] = ~c->r[A1];
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A3], 1, c->r[A1]);
    switch_half(c, 0);
    switch_half(c, 0x20);
    c->r[A1] = mov_ld(c, DIRQTIMER, 0);
    c->r[A1] = gsp_add(c, c->r[A1], 1, 0);
    gsp_st(c, DIRQTIMER, 0, c->r[A1]);
    c->r[A1] = 5;                                                   // movk
    c->r[A2] = mov(c, C_FLAGS);
    do {
        LEAF_BLK(0xFF80BF90u, 2);                                   // ALL_COUNTERS_DONE
        c->r[A3] = mov(c, gsp_sext(gsp_rd(c, c->r[A2], 8), 8));
        if (!c->z) {
            LEAF_BLK(0xFF80BFB0u, 2);
            c->r[A3] = gsp_sub(c, c->r[A3], 1, 0);
            gsp_st(c, c->r[A2], 0, c->r[A3]);
        }
        LEAF_BLK(0xFF80BFD0u, 2);                                   // NO_WORRY_COUNTER
        c->r[A2] = gsp_add(c, c->r[A2], 8, 0);
    } while (--c->r[A1] != 0);                                      // dsjs
    LEAF_BLK(0xFF80BFF0u, 10);
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    setf1(c);
    c->r[A1] = 1;                                                   // movk
    gsp_st(c, INTENB_DIP, 0, c->r[A1]);
    setf16(c);
    c->r[A0] = mov_ld(c, DIRQCNT, 0);
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    gsp_st(c, DIRQCNT, 0, c->r[A0]);
    c->r[A0] = gsp_sll(c, c->r[A0], 29);
    if (c->z) {
        hit(p_d_8th);
        LEAF_BLK(0xFF80C0F0u, 3);
        c->r[A0] = mov_ld(c, DIRQTIMER, 0);
        gsp_sub(c, c->r[A0], 400, 0);
        if (!c->c) {                                                // jahs init_prog
            c->pc = INIT_PROG;
            return false;
        }
        LEAF_BLK(0xFF80C170u, 2);
        c->r[A0] = mov_ld(c, C_FRAC, 0);
        if (!c->z) {
            LEAF_BLK(0xFF80C1B0u, 4);
            c->r[A0] = gsp_sll(c, c->r[A0], 24);
            c->r[A0] = gsp_srl(c, c->r[A0], 24);
            c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
            gsp_st(c, C_FRAC, 0, c->r[A0]);
        }
        LEAF_BLK(0xFF80C210u, 2);                                   // #nfrc
        c->r[A0] = mov_ld(c, COINCNTR, 1);
        if (!c->z) {
            hit(p_d_coins);
            LEAF_BLK(0xFF80C250u, 2);
            c->r[A4] = 2;                                           // movk
            c->r[A5] = mov(c, COINCNTR);
            do {
                LEAF_BLK(0xFF80C290u, 2);                           // ccntr0l
                c->r[A1] = mov(c, gsp_sext(gsp_rd(c, c->r[A5], 8), 8));
                if (!c->z) {
                    LEAF_BLK(0xFF80C2B0u, 2);
                    c->r[A2] = mov(c, gsp_sext(gsp_rd(c, c->r[A5] + 16, 8), 8));
                    if (c->z) {
                        LEAF_BLK(0xFF80C2E0u, 4);
                        c->r[A2] = 2;                               // movk
                        gsp_wr(c, c->r[A5] + 16, 8, c->r[A2]);
                        c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
                        gsp_wr(c, c->r[A5], 8, c->r[A1]);
                    }
                }
                LEAF_BLK(0xFF80C330u, 2);                           // c_cntr0
                c->r[A5] = gsp_add(c, c->r[A5], 8, 0);
            } while (--c->r[A4] != 0);
            LEAF_BLK(0xFF80C350u, 3);
            c->r[A2] = 0;
            c->z = 1;
            c->r[A3] = 1;                                           // movk
            c->r[A4] = 2;                                           // movk
            do {
                LEAF_BLK(0xFF80C380u, 2);                           // c_cntr1l
                c->r[A0] = mov(c, gsp_sext(gsp_rd(c, c->r[A5], 8), 8));
                if (!c->z) {
                    LEAF_BLK(0xFF80C3A0u, 3);
                    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
                    gsp_wr(c, c->r[A5], 8, c->r[A0]);
                    if (!c->z) {
                        LEAF_BLK(0xFF80C3D0u, 1);
                        c->r[A2] = gsp_add(c, c->r[A2], c->r[A3], 0);
                    }
                }
                LEAF_BLK(0xFF80C3E0u, 3);                           // c_cntr1
                c->r[A3] = gsp_sll(c, c->r[A3], 1);
                c->r[A5] = gsp_add(c, c->r[A5], 8, 0);
            } while (--c->r[A4] != 0);
            LEAF_BLK(0xFF80C410u, 4);
            c->r[A0] = mov_ld(c, COIN_COUNTER_ADDR, 1);
            c->r[A2] |= 32;
            c->z = c->r[A2] == 0;
            c->r[A2] &= 0x21;
            c->z = c->r[A2] == 0;
            gsp_st(c, c->r[A0], 0, c->r[A2]);
        }
        LEAF_BLK(0xFF80C4B0u, 4);                                   // l_dog
        c->r[A0] = mov_ld(c, WATCHDOG_ADDR, 1);                     // the watchdog: the engine has none (no write)
        c->r[A14] = in_word(c, kInVcount, VCOUNT);
        gsp_st(c, DMA_BOG, 0, c->r[A14]);
    }
    LEAF_BLK(DIRQX, 3);                                             // dirqx
    restore_regs(c);
    gsp_set_st(c, gsp_pop(c));                                      // reti
    c->pc = gsp_pop(c);
    return false;
}

template <uint32_t A>
bool dirq_entry(gsp_t *c, Blocks &blk)
{
    return dirq_at(c, blk, A);
}

}  // namespace

bool dirq_take(gsp_t *c)
{
    Blocks blk{c, false};  // its first block checked as the dispatch would (time left, no interrupt waiting)
    return dirq_at(c, blk, DIRQ);
}

bool register_dirq(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"DIRQ", DIRQ}, {"switch_stack", SWITCH_STACK}, {"pal_transfer", PAL_TRANSFER}, {"DISPLAY", DISPLAY_A},
        {"_aquire_time", AQUIRE_TIME}, {"_get_time", GET_TIME}, {"_AlarmClock", ALARM_CLOCK},
        {"init_prog", INIT_PROG}, {"di50", DI50}, {"di400", 0xFF80B6A0u}, {"_no_gt", NO_GT}, {"dirqx", DIRQX},
        {"dirqtimer", DIRQTIMER}, {"dirqdraw", DIRQDRAW}, {"dpageflip", DPAGEFLIP}, {"FSWITCH", FSWITCH},
        {"switches_cur", SWITCHES_CUR}, {"C_FLAGS", C_FLAGS}, {"COINCNTR", COINCNTR}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("MAIN.ASM (DIRQ) is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"switch_stack", SWITCH_STACK, leaf_entry<switch_stack>}})) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {DIRQ, leaf_entry<dirq_entry<DIRQ>>},           {R_SWSTACK, leaf_entry<dirq_entry<R_SWSTACK>>},
        {DQWAIT, leaf_entry<dirq_entry<DQWAIT>>},       {DWAIT, leaf_entry<dirq_entry<DWAIT>>},
        {R_PALT, leaf_entry<dirq_entry<R_PALT>>},       {R_DISPLAY, leaf_entry<dirq_entry<R_DISPLAY>>},
        {R_AQUIRE, leaf_entry<dirq_entry<R_AQUIRE>>},   {R_GETTIME, leaf_entry<dirq_entry<R_GETTIME>>},
        {NO_GT, leaf_entry<dirq_entry<NO_GT>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "DIRQ (the interrupt, a return into it, or a wait loop)")) {
            error = "cannot register native DIRQ entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native
