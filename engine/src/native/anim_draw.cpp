// ANIM.ASM set_images: once a tick each wrestler's picture is laid out on his DMA objects (OBJ_BASE, MAX_PIECES of
// them): his shadow, the image's pieces, the second image (two-part frames) and the image attached to him (what
// he holds). Positions: x from OBJ_XPOS, y = z * Y_SCALE (the floor's perspective), depth from z (OBJ_PRIORITY).
//
// A new attached image needs its palette (pal_getf, the original's): the native code gives up there.
#include "native/native.h"

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

// Wrestler process.
constexpr uint32_t OBJ_XPOS = 0x100, OBJ_YPOSINT = 0x130, OBJ_ZPOS = 0x140, OBJ_ZPOSINT = 0x150,
                   OBJ_PRIORITY = 0x160, ATTACHIMG_XOFF = 0x400, ATTACHIMG_YOFF = 0x410, ATTACHIMG_ZOFF = 0x420,
                   INRING = 0x560, GROUND_Y = 0x570, PLYR_SHADOW = 0x620, ANIMODE = 0x660, CUR_FRAME = 0x6C0,
                   ANIMODE2 = 0x6E0, CUR_FRAME2 = 0x740, OBJ_BASE = 0x760, OBJ_CONTROL = 0x780, OBJ_CONST = 0x790,
                   OBJ_PAL = 0x7A0, ATTIMG_IMG = 0x8C0, ATTIMG_CUR_FRAME = 0x8E0, ATTIMG_LAST_FRAME = 0x900;
// DMA object.
constexpr uint32_t OXVAL = 0x80, OXPOS = 0x90, OYVAL = 0xA0, OYPOS = 0xB0, OZVAL = 0xC0, OFLAGS = 0xE0, OCTRL = 0xF0,
                   OSAG = 0x110, OSIZE = 0x130, OPAL = 0x150, OCONST = 0x160, OIMG = 0x170, ODXOFF = 0x220,
                   ODYOFF = 0x230;
// Image header.
constexpr uint32_t IPCOUNT = 0xFFFFFFF0u, ISIZE = 0x00, IANIOFFX = 0x20, IANIOFFY = 0x30, ISAG = 0x40, ICTRL = 0x60,
                   IANI2X = 0x70, IANI2Y = 0x80, ICBZ = 0xF0;
constexpr uint32_t NUM_WRES = 7, MAX_PIECES = 6, Y_SCALE_MULTIPLIER = 0x3566, DMAWNZ = 0x8002, M_FLIPH = 0x10,
                   MODE_END = 1, OFFSCREEN_X = 0xFF9Cu << 16;  // [-100,0] (an XY constant, not an address)
constexpr int B_FLIPH = 4, MODE_NOSHADOW_BIT = 12, MODE_INVISIBLE_BIT = 15;

constexpr uint32_t SET_IMAGES = 0xFF856420u;

uint32_t process_ptrs, shadow_img, pcnt, pal_getf;

Probe p_img_outside("set_images: outside the ring, far side"), p_img_noshadow("set_images: no shadow");
Probe p_img_invisible("set_images: invisible"), p_img_second("set_images: second image");
Probe p_img_attached("set_images: attached image"), p_img_attached_new("set_images: new attached image (original)");
Probe p_img_attached_flip("set_images: attached image flipped");

// __blk535#plot_object: the next DMA object (*a3+) shows image a0 at a5 (x), a6 (y), with offsets a10/a11 and
// control a7.
bool plot_object(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF857760u, 19);
    c->r[A8] = mov_ld(c, c->r[A3], 1);
    c->r[A3] += c->fs[1];
    gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A5]);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A6]);
    gsp_st(c, c->r[A8] + OZVAL, 1, gsp_ld(c, c->r[A13] + OBJ_PRIORITY, 1));
    gsp_st(c, c->r[A8] + OIMG, 1, c->r[A0]);
    gsp_st(c, c->r[A8] + OSIZE, 1, gsp_ld(c, c->r[A0] + ISIZE, 1));
    gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A0] + ISAG, 1));
    c->r[A1] = mov_ld(c, c->r[A0] + IANIOFFX, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A10], 0);
    gsp_st(c, c->r[A8] + ODXOFF, 0, c->r[A1]);
    c->r[A1] = mov_ld(c, c->r[A0] + IANIOFFY, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A11], 0);
    gsp_st(c, c->r[A8] + ODYOFF, 0, c->r[A1]);
    gsp_wr(c, c->r[A8] + OCTRL + 7, 8, gsp_sext(gsp_rd(c, c->r[A0] + ICTRL + 7, 8), 8));  // movb
    c->fs[0] = 6;                                                   // setf 6,0,0
    c->fe[0] = 0;
    gsp_st(c, c->r[A8] + OCTRL, 0, c->r[A7]);
    c->fs[0] = 16;                                                  // setf 16,1,0
    c->fe[0] = 1;
    gsp_st(c, c->r[A8] + OCONST, 0, gsp_ld(c, c->r[A13] + OBJ_CONST, 0));
    leaf_rets(c);
    return true;
}

// The further pieces of a multi-part image (a0 at its IANI2Y field, a4 = IPCOUNT): one plot_object each. `at` is
// the loop block (2), then +0x20 (2, ends in the callr), +0x60 (3, the palette, back to the loop).
bool more_pieces(gsp_t *c, Blocks &blk, uint32_t at)
{
    for (;;) {
        LEAF_BLK(at, 2);
        c->r[A4] = gsp_sub(c, c->r[A4], 1, 0);
        if (c->z) return true;
        LEAF_BLK(at + 0x20, 2);
        c->r[A0] = gsp_add(c, c->r[A0], ICBZ - IANI2Y, 0);
        if (!call_leaf(c, at + 0x60, plot_object)) return false;
        LEAF_BLK(at + 0x60, 3);
        c->r[A1] = mov_ld(c, c->r[A13] + OBJ_PAL, 0);
        gsp_st(c, c->r[A8] + OPAL, 0, c->r[A1]);
    }
}

// After plot_object of an image's first piece: its palette, then a4 = its piece count.
void first_piece_done(gsp_t *c)
{
    c->r[A1] = mov_ld(c, c->r[A13] + OBJ_PAL, 0);
    gsp_st(c, c->r[A8] + OPAL, 0, c->r[A1]);
    c->r[A4] = mov_ld(c, c->r[A0] + IPCOUNT, 0);
    c->r[A0] = gsp_add(c, c->r[A0], IANI2Y, 0);
}

// __blk535#set_image: the wrestler a13.
bool set_image(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF856530u, 4);
    c->r[A0] = mov_ld(c, c->r[A13] + OBJ_ZPOS, 1);                  // depth: z, in front of the ring
    c->r[A0] |= 0x10000000u;
    c->z = c->r[A0] == 0;
    c->r[A14] = mov_ld(c, c->r[A13] + INRING, 0);
    if (!c->z) {
        LEAF_BLK(0xFF8565B0u, 2);
        gsp_sub(c, c->r[A0], 0x15AC0000u, 0);
        if (!is_gt(c)) {                                            // outside, behind the ring: behind it
            hit(p_img_outside);
            LEAF_BLK(0xFF8565F0u, 1);
            c->r[A0] = gsp_sub(c, c->r[A0], 0x01E50000u, 0);
        }
    }
    LEAF_BLK(0xFF856620u, 12);
    gsp_st(c, c->r[A13] + OBJ_PRIORITY, 1, c->r[A0]);
    c->r[A5] = mov_ld(c, c->r[A13] + OBJ_XPOS, 1);
    c->r[A0] = mov(c, Y_SCALE_MULTIPLIER);
    c->r[A1] = mov_ld(c, c->r[A13] + OBJ_ZPOSINT, 0);
    gsp_mpyu(c, A0, A1);
    c->r[A6] = mov(c, c->r[A1]);
    c->r[A3] = mov_ld(c, c->r[A13] + OBJ_BASE, 1);
    c->r[A0] = mov(c, c->r[A3]);
    c->r[A1] = MAX_PIECES;                                          // movk
    c->r[A14] = mov(c, OFFSCREEN_X);
    c->r[A2] = mov_ld(c, c->r[A13] + OBJ_PRIORITY, 1);
    c->r[A7] = 0;
    c->z = 1;
    do {                                                            // all his objects off screen, no image
        LEAF_BLK(0xFF856760u, 6);
        c->r[A8] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        gsp_st(c, c->r[A8] + OSAG, 1, c->r[A7]);
        gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A14]);
        gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A6]);
        gsp_st(c, c->r[A8] + OZVAL, 1, c->r[A2]);
    } while (--c->r[A1] != 0);                                      // dsj
    // the shadow: on the ground, below everything on his side of the ropes
    LEAF_BLK(0xFF856800u, 13);
    c->r[A7] = mov_ld(c, c->r[A13] + OBJ_CONTROL, 0);
    c->r[A7] &= 0x30;
    c->z = c->r[A7] == 0;
    c->r[A7] |= DMAWNZ;
    c->z = c->r[A7] == 0;
    c->r[A10] = 0;
    c->z = 1;
    c->r[A11] = mov_ld(c, c->r[A13] + GROUND_Y, 0);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A13] + PLYR_SHADOW, 0, 0);
    c->r[A0] = mov(c, shadow_img);
    c->r[A14] = mov_ld(c, c->r[A13] + OBJ_PRIORITY, 1);
    push_l(c, c->r[A14]);
    c->r[A14] = mov(c, 0x13C80000u);
    c->r[A1] = mov_ld(c, c->r[A13] + INRING, 0);
    if (!c->z) {
        LEAF_BLK(0xFF8569A0u, 1);
        c->r[A14] = mov(c, 0x106A0000u);
    }
    LEAF_BLK(0xFF8569D0u, 2);
    gsp_st(c, c->r[A13] + OBJ_PRIORITY, 1, c->r[A14]);
    if (!call_leaf(c, 0xFF856A10u, plot_object)) return false;
    LEAF_BLK(0xFF856A10u, 6);
    c->r[A14] = pop_l(c);
    gsp_st(c, c->r[A13] + OBJ_PRIORITY, 1, c->r[A14]);
    c->r[A0] = mov_ld(c, c->r[A8] + OXPOS, 0);
    c->r[A14] = mov_ld(c, c->r[A13] + ANIMODE, 0);
    c->z = !((c->r[A14] >> MODE_NOSHADOW_BIT) & 1);
    if (!c->z) {
        hit(p_img_noshadow);
        LEAF_BLK(0xFF856AA0u, 1);
        c->r[A0] = 0;
        c->z = 1;
    }
    // the shadow flickers: drawn on alternate ticks (bit 0 of OXPOS)
    LEAF_BLK(0xFF856AB0u, 11);
    c->r[A0] &= ~1u;
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, pcnt, 0);
    c->r[A1] &= 1;
    c->z = c->r[A1] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    c->r[A1] = mov_ld(c, c->r[A8] + OYPOS, 0);
    c->r[A1] &= 1;
    c->z = c->r[A1] == 0;
    c->r[A0] ^= c->r[A1];
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A8] + OXPOS, 0, c->r[A0]);
    c->r[A14] = mov_ld(c, c->r[A13] + ANIMODE, 0);
    c->z = !((c->r[A14] >> MODE_INVISIBLE_BIT) & 1);
    if (!c->z) {
        hit(p_img_invisible);
        goto done2;
    }
    // the image
    LEAF_BLK(0xFF856C10u, 6);
    c->r[A7] = mov_ld(c, c->r[A13] + OBJ_CONTROL, 0);
    c->r[A7] &= 0x3F;
    c->z = c->r[A7] == 0;
    c->r[A10] = 0;
    c->z = 1;
    c->r[A11] = mov_ld(c, c->r[A13] + OBJ_YPOSINT, 0);
    c->r[A0] = mov_ld(c, c->r[A13] + CUR_FRAME, 1);
    if (!call_leaf(c, 0xFF856CD0u, plot_object)) return false;
    LEAF_BLK(0xFF856CD0u, 4);
    first_piece_done(c);
    if (!more_pieces(c, blk, 0xFF856D50u)) return false;
    // the second image, placed by the two frames' anchors (IANI2X = -1: none)
    LEAF_BLK(0xFF856E00u, 4);
    c->r[A9] = mov_ld(c, c->r[A13] + CUR_FRAME, 1);
    c->r[A14] = mov_ld(c, c->r[A9] + IANI2X, 1);
    c->r[A14] = gsp_add(c, c->r[A14], 1, 0);
    if (c->z) {
        LEAF_BLK(0xFF857080u, 2);
        c->r[A0] = mov(c, MODE_END);
        gsp_st(c, c->r[A13] + ANIMODE2, 0, c->r[A0]);
    } else {
        hit(p_img_second);
        LEAF_BLK(0xFF856E60u, 9);
        c->r[A10] = mov_ld(c, c->r[A9] + IANIOFFX, 0);
        c->r[A14] = mov_ld(c, c->r[A9] + IANI2X, 0);
        c->r[A10] = gsp_sub(c, c->r[A10], c->r[A14], 0);
        c->r[A1] = mov_ld(c, c->r[A9] + IANIOFFY, 0);
        c->r[A14] = mov_ld(c, c->r[A9] + IANI2Y, 0);
        c->r[A1] = gsp_sub(c, c->r[A1], c->r[A14], 0);
        c->r[A11] = gsp_add(c, c->r[A11], c->r[A1], 0);
        c->r[A0] = mov_ld(c, c->r[A13] + CUR_FRAME2, 1);
        if (!call_leaf(c, 0xFF856F50u, plot_object)) return false;
        LEAF_BLK(0xFF856F50u, 4);
        first_piece_done(c);
        if (!more_pieces(c, blk, 0xFF856FD0u)) return false;
    }
done2:                                                              // the attached image
    LEAF_BLK(0xFF8570C0u, 3);
    c->r[A8] = mov_ld(c, c->r[A13] + ATTIMG_IMG, 1);
    c->r[A0] = mov_ld(c, c->r[A13] + ATTIMG_CUR_FRAME, 1);
    if (c->z) {                                                     // none: its object off screen
        LEAF_BLK(0xFF857110u, 4);
        gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A0]);
        c->r[A0] = mov(c, OFFSCREEN_X);
        gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A0]);
        leaf_rets(c);
        return true;
    }
    hit(p_img_attached);
    LEAF_BLK(0xFF857190u, 3);
    c->r[A1] = mov_ld(c, c->r[A13] + ATTIMG_LAST_FRAME, 1);
    gsp_sub(c, c->r[A1], c->r[A0], 0);
    if (!c->z) {                                                    // a new one: its palette is the original's
        hit(p_img_attached_new);
        LEAF_BLK(0xFF8571D0u, 6);
        c->r[A8] = mov_ld(c, c->r[A13] + ATTIMG_IMG, 1);
        gsp_st(c, c->r[A8] + OIMG, 1, c->r[A0]);
        gsp_st(c, c->r[A8] + OSIZE, 1, gsp_ld(c, c->r[A0] + ISIZE, 1));
        gsp_st(c, c->r[A8] + OSAG, 1, gsp_ld(c, c->r[A0] + ISAG, 1));
        c->r[A0] = mov_ld(c, c->r[A0] + 0x70, 1);                   // ICMAP
        call_original(c, pal_getf, 0xFF8572C0u);
        return false;
    }
    LEAF_BLK(0xFF857440u, 5);                                       // #no_change: place it
    c->r[A1] = 0;
    c->z = 1;
    c->r[A0] = mov_ld(c, c->r[A13] + ATTACHIMG_XOFF, 0);
    c->r[A14] = mov_ld(c, c->r[A13] + OBJ_CONTROL, 0);
    c->z = !((c->r[A14] >> B_FLIPH) & 1);
    if (!c->z) {
        hit(p_img_attached_flip);
        LEAF_BLK(0xFF8574B0u, 2);
        c->r[A1] = mov(c, M_FLIPH);
        c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
    }
    LEAF_BLK(0xFF8574E0u, 23);
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A5], 0);
    gsp_st(c, c->r[A8] + OXVAL, 1, c->r[A0]);
    c->r[A0] = mov_ld(c, c->r[A8] + OFLAGS, 0);
    c->r[A0] &= ~M_FLIPH;
    c->z = c->r[A0] == 0;
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A8] + OFLAGS, 0, c->r[A0]);
    c->r[A0] = mov_ld(c, c->r[A13] + ATTACHIMG_YOFF, 0);
    c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A0] = gsp_sub(c, 0, c->r[A0], 0);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A6], 0);
    gsp_st(c, c->r[A8] + OYVAL, 1, c->r[A0]);
    c->r[A0] = mov_ld(c, c->r[A13] + OBJ_PRIORITY, 1);
    c->r[A1] = mov_ld(c, c->r[A13] + ATTACHIMG_ZOFF, 0);
    c->r[A1] = gsp_sll(c, c->r[A1], 16);
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
    gsp_st(c, c->r[A8] + OZVAL, 1, c->r[A0]);
    c->r[A11] = mov_ld(c, c->r[A13] + OBJ_YPOSINT, 0);
    c->r[A0] = mov_ld(c, c->r[A8] + OIMG, 1);
    c->r[A1] = mov_ld(c, c->r[A0] + IANIOFFY, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A11], 0);
    gsp_st(c, c->r[A8] + ODYOFF, 0, c->r[A1]);
    gsp_st(c, c->r[A8] + ODXOFF, 0, gsp_ld(c, c->r[A0] + IANIOFFX, 0));
    LEAF_BLK(0xFF857750u, 1);                                       // #skip: rets
    leaf_rets(c);
    return true;
}

}  // namespace

bool set_images(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(SET_IMAGES, 3);
    push_l(c, c->r[A13]);
    c->r[A1] = mov(c, process_ptrs);
    c->r[A2] = mov(c, NUM_WRES);
    do {
        LEAF_BLK(0xFF856480u, 2);
        c->r[A13] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        if (!c->z) {
            LEAF_BLK(0xFF8564A0u, 3);
            push_l(c, c->r[A1]);
            push_l(c, c->r[A2]);
            if (!call_leaf(c, 0xFF8564E0u, set_image)) return false;
            LEAF_BLK(0xFF8564E0u, 2);
            c->r[A2] = pop_l(c);
            c->r[A1] = pop_l(c);
        }
        LEAF_BLK(0xFF856500u, 1);
    } while (--c->r[A2] != 0);                                      // dsj
    LEAF_BLK(0xFF856510u, 2);
    c->r[A13] = pop_l(c);
    leaf_rets(c);
    return true;
}

bool register_anim_draw(const SymbolLookup &sym, std::string &error)
{
    process_ptrs = need(sym, "process_ptrs", error);
    shadow_img = need(sym, "shadow", error);
    pcnt = need(sym, "PCNT", error);
    pal_getf = need(sym, "pal_getf", error);
    if (!error.empty()) return false;
    return register_leaves(sym, error, {
        {"set_images", SET_IMAGES, leaf_entry<set_images>},
    });
}

}  // namespace wwf::native
