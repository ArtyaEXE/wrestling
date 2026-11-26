// UTIL.ASM: screen-change helpers that wait on the hardware or clear tables.
//  - ZERO_BITS: BAKBITS (625 words) cleared;
//  - dirq_wait: until dirqtimer changes (the display interrupt ran);
//  - display_blank / display_unblank: interrupts off, until VCOUNT reaches EOSINT, then HEBLNK = HSBLNK / HEBLNKINIT.
// Every loop block is an entry of its own: a stop there (the budget, an interrupt) comes back natively.
#include "native/native.h"
#include "game/screen_wipe.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14, SP, B0 };

constexpr uint32_t ZERO_BITS = 0xFF80CFC0u, KILUP = 0xFF80D020u, ZB_RETS = 0xFF80D040u, DIRQ_WAIT = 0xFF810080u,
                   DIRQWLP = 0xFF8100B0u, DW_RETS = 0xFF810100u, BLANK = 0xFF810370u, BLANK_LP = 0xFF810380u,
                   BLANK_SET = 0xFF8103E0u, UNBLANK = 0xFF810460u, UNBLANK_LP = 0xFF810470u,
                   UNBLANK_SET = 0xFF8104D0u;
constexpr uint32_t BAKBITS = 0x010EFA00u, DIRQTIMER = 0x0105C250u, VCOUNT = 0xC00001D0u, HSBLNK = 0xC0000020u,
                   HEBLNK = 0xC0000010u, EOSINT = 0x112, HEBLNKINIT = 0x65;

Probe p_zb("ZERO_BITS"), p_dw("dirq_wait: still waiting"), p_bl("display_blank / unblank: waiting for EOSINT");

bool zero_bits_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == ZERO_BITS) {
        hit(p_zb);
        LEAF_BLK(ZERO_BITS, 3);
        c->r[A0] = 0;
        c->z = 1;
        c->r[A2] = mov(c, 10000 / 16);
        c->r[A1] = mov(c, BAKBITS);
    }
    do {
        LEAF_BLK(KILUP, 2);
        gsp_st(c, c->r[A1], 0, c->r[A0]);
        c->r[A1] += c->fs[0];
    } while (--c->r[A2] != 0);                                      // dsjs
    LEAF_BLK(ZB_RETS, 1);
    leaf_rets(c);
    return true;
}

bool dirq_wait_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == DIRQ_WAIT) {
        LEAF_BLK(DIRQ_WAIT, 1);
        c->r[A0] = mov_ld(c, DIRQTIMER, 0);
    }
    for (;;) {
        LEAF_BLK(DIRQWLP, 3);
        c->r[A1] = mov_ld(c, DIRQTIMER, 0);
        gsp_sub(c, c->r[A1], c->r[A0], 0);
        if (!c->z) break;
        hit(p_dw);
    }
    if (game::resume_screen_wipe(c)) return false;
    LEAF_BLK(DW_RETS, 1);
    leaf_rets(c);
    return true;
}

// display_blank (UNBLANK false) / display_unblank from its entry or its #lp.
template <bool UN>
bool blank_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == (UN ? UNBLANK : BLANK)) {
        LEAF_BLK(UN ? UNBLANK : BLANK, 1);
        c->st_rest &= ~GSP_ST_IE;                                   // dint
    }
    for (;;) {
        LEAF_BLK(UN ? UNBLANK_LP : BLANK_LP, 3);
        c->r[A0] = mov_ld(c, VCOUNT, 0);
        gsp_sub(c, c->r[A0], EOSINT, 0);
        if (!is_lt(c)) break;
        hit(p_bl);
    }
    LEAF_BLK(UN ? UNBLANK_SET : BLANK_SET, 4);
    if (UN)
        c->r[A0] = mov(c, HEBLNKINIT);
    else
        c->r[A0] = mov_ld(c, HSBLNK, 0);
    gsp_st(c, HEBLNK, 0, c->r[A0]);
    c->st_rest |= GSP_ST_IE;                                        // eint
    leaf_rets(c);
    return true;
}

// DISPLAY.ASM display_init: interrupts off; the DMA reset (control, color map, window, scale; b13 = -1: the queue
// empty); the bitmap cleared, the erase line at 510 set; WHICH_SCREEN = DUMRETS, the screen window and
// special_screen cleared; clear_objs (the original's, a native continuation after it); the status back.
constexpr uint32_t DISPLAY_INIT = 0xFF802930u, DI_CLP = 0xFF802C60u, DI_LP = 0xFF802D00u, DI_R_CLEAR = 0xFF802E40u,
                   CLEAR_OBJS = 0xFF802E60u;
Probe p_di("display_init");
bool display_init_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case DISPLAY_INIT: break;
    case DI_CLP: goto clp;
    case DI_LP: goto lp;
    case DI_R_CLEAR: goto r_clear;
    default: return false;
    }
    hit(p_di);
    LEAF_BLK(DISPLAY_INIT, 21);
    gsp_push(c, gsp_get_st(c));                                     // pushst
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A0] = mov(c, 0x404);                                       // DIE+X2E
    gsp_st(c, 0xC0000110u, 0, c->r[A0]);                            // INTENB
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, 0x01A00010u, 0, c->r[A0]);                            // DMACTRL
    gsp_st(c, 0x01A00010u, 0, c->r[A0]);
    gsp_st(c, 0x01A80080u, 0, c->r[A0]);                            // CMAPSEL
    gsp_st(c, 0x01A000E0u, 0, c->r[A0]);                            // DMATEST
    gsp_st(c, 0x01A000F0u, 0, c->r[A0]);                            // DMACONF
    c->r[A1] = mov(c, 0x01FF0000u);
    gsp_st(c, 0x01A000C0u, 1, c->r[A1]);                            // DMAWINDOW
    c->r[A1] = mov(c, 0x30);
    gsp_st(c, 0x01A000F0u, 0, c->r[A1]);
    c->r[A1] = mov(c, 0x01FD0000u);
    gsp_st(c, 0x01A000C0u, 1, c->r[A1]);
    c->r[A1] = mov(c, 0x01000100u);
    gsp_st(c, 0x01A000A0u, 1, c->r[A1]);                            // DMASCALEX
    c->r[29] = mov(c, 0xFFFFFFFFu);                                 // b13
    c->r[A1] = 0;
    c->z = 1;
    c->r[B0] = mov(c, 0x7F80);                                      // (SCRNE-512*8*2)/64
clp:
    do {
        LEAF_BLK(DI_CLP, 3);                                        // #clp
        gsp_st(c, c->r[A1], 1, c->r[A0]);
        c->r[A1] += c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A0]);
        c->r[A1] += c->fs[1];
    } while (--c->r[B0] != 0);
    LEAF_BLK(0xFF802C90u, 3);
    c->r[A1] = mov(c, 0x001FE000u);                                 // 510*512*8
    c->r[A14] = mov(c, 0);                                          // ERASECOL
    c->r[B0] = mov(c, 0x200);
lp:
    do {
        LEAF_BLK(DI_LP, 2);                                         // #lp
        gsp_st(c, c->r[A1], 0, c->r[A14]);
        c->r[A1] += c->fs[0];
    } while (--c->r[B0] != 0);
    LEAF_BLK(0xFF802D20u, 7);
    c->r[A1] = mov(c, 0xFF9A6BF0u);                                 // DUMRETS
    gsp_st(c, 0x011640F0u, 1, c->r[A1]);                            // WHICH_SCREEN
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, 0x01164110u, 1, c->r[A0]);                            // TOP_LEFT
    gsp_st(c, 0x01164130u, 1, c->r[A0]);                            // BOT_RIGHT
    gsp_st(c, 0x01164380u, 0, c->r[A0]);                            // special_screen
    call_original(c, CLEAR_OBJS, DI_R_CLEAR);                       // callr clear_objs
    return false;
r_clear:
    LEAF_BLK(DI_R_CLEAR, 2);
    gsp_set_st(c, gsp_pop(c));                                      // popst
    leaf_rets(c);
    return true;
}
template <uint32_t A>
bool di_entry(gsp_t *c, Blocks &blk)
{
    return display_init_at(c, blk, A);
}

template <uint32_t A>
bool zb_entry(gsp_t *c, Blocks &blk)
{
    return zero_bits_at(c, blk, A);
}
template <uint32_t A>
bool dw_entry(gsp_t *c, Blocks &blk)
{
    return dirq_wait_at(c, blk, A);
}
template <bool UN, uint32_t A>
bool bl_entry(gsp_t *c, Blocks &blk)
{
    return blank_at<UN>(c, blk, A);
}

}  // namespace

bool register_waits(const SymbolLookup &sym, std::string &error)
{
    if (sym("ZERO_BITS") != ZERO_BITS || sym("KILUP") != KILUP || sym("dirq_wait") != DIRQ_WAIT ||
        sym("dirqwlp") != DIRQWLP || sym("display_blank") != BLANK || sym("display_unblank") != UNBLANK ||
        sym("BAKBITS") != BAKBITS || sym("dirqtimer") != DIRQTIMER || sym("display_init") != DISPLAY_INIT ||
        sym("clear_objs") != CLEAR_OBJS) {
        error = "UTIL.ASM is not laid out as expected (ZERO_BITS / dirq_wait / display_blank)";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {ZERO_BITS, leaf_entry<zb_entry<ZERO_BITS>>},     {KILUP, leaf_entry<zb_entry<KILUP>>},
        {DIRQ_WAIT, leaf_entry<dw_entry<DIRQ_WAIT>>},     {DIRQWLP, leaf_entry<dw_entry<DIRQWLP>>},
        {BLANK, leaf_entry<bl_entry<false, BLANK>>},      {BLANK_LP, leaf_entry<bl_entry<false, BLANK_LP>>},
        {UNBLANK, leaf_entry<bl_entry<true, UNBLANK>>},   {UNBLANK_LP, leaf_entry<bl_entry<true, UNBLANK_LP>>},
        {DISPLAY_INIT, leaf_entry<di_entry<DISPLAY_INIT>>}, {DI_CLP, leaf_entry<di_entry<DI_CLP>>},
        {DI_LP, leaf_entry<di_entry<DI_LP>>},             {DI_R_CLEAR, leaf_entry<di_entry<DI_R_CLEAR>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "UTIL waits (an entry or a loop block)")) {
            error = "cannot register native UTIL wait entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native
