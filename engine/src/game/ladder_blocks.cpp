// PROGRESS.ASM: sliding and clipping the fourteen fixed blocks on the match ladder.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kSource = 32, kDestination = 64, kSize = 96, kUnclippedSource = 160, kStride = 192;
uint32_t first_block, move_entry, top, bottom, left_edge, right_edge, prcslp;
constexpr uint32_t kOpenReturn = 0xff9aac20u, kOpenWake = 0xff9aad30u, kOpenEnd = 0xff9aad50u,
                   kCloseReturn = 0xff9ab400u, kCloseWake = 0xff9ab510u, kCloseEnd = 0xff9ab530u;
using native::hit;
using native::Probe;
Probe no_source("MOVE_BLOC: empty"), left("MOVE_BLOC: left half"), right("MOVE_BLOC: right half"),
    clipped("MOVE_BLOC: clip left source"), shown("MOVE_BLOC: visible"), hidden("MOVE_BLOC: hidden"),
    slide("progress screen: blocks slide (a tick)");

int finish_block(gsp_t *c, bool visible)
{
    auto &r = c->r;
    r[A1] = native::mov_ld(c, r[A2], 1);
    if (visible) {
        hit(shown);
        r[A1] |= 0x80000000u;
    } else {
        hit(hidden);
        r[A1] &= 0x7fffffffu;
        c->c = 0;  // SLL 1 followed by SRL 1.
    }
    c->z = r[A1] == 0;
    gsp_st(c, r[A2], 1, r[A1]);
    return returns(c);
}

int move_block(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t block = r[A2];
    r[A0] = native::mov_ld(c, block + kSource, 1);
    if (!r[A0]) {
        hit(no_source);
        return returns(c);
    }
    const uint32_t x = rd_word(c, block + kDestination);
    if (static_cast<int32_t>(x) >= 200) {
        hit(right);
        r[A0] = x - r[A9];
        gsp_st(c, block + kDestination, 0, r[A0]);
        const uint32_t edge = r[A0] - 400;
        if (static_cast<int32_t>(rd_word(c, right_edge)) > static_cast<int32_t>(edge))
            gsp_st(c, right_edge, 0, edge);
        r[A3] = rd_word(c, block + kSize) + edge;
        const uint32_t excess = static_cast<int32_t>(r[A3]) < 0 ? 0 : r[A3];
        gsp_st(c, block, 0, excess);
        gsp_sub(c, r[A0], 399, 0);
        return finish_block(c, !native::is_gt(c));
    }

    hit(left);
    // The low control word records the previous clip. Undo it before applying this frame's step.
    r[A0] = x - rd_word(c, block) + r[A9];
    r[A11] = r[A0];
    const uint32_t far_edge = rd_word(c, block + kSize) + r[A0];
    if (static_cast<int32_t>(rd_word(c, left_edge)) < static_cast<int32_t>(far_edge))
        gsp_st(c, left_edge, 0, far_edge);
    r[A3] = gsp_ld(c, block + kUnclippedSource, 1);
    r[A1] = 0;
    if (static_cast<int32_t>(r[A0]) < 0) {
        hit(clipped);
        r[A0] = 0u - r[A0];
        r[A1] = r[A0];
        r[A5] = (rd_word(c, block + 16) >> 12) & 7;
        gsp_mpyu(c, A1, A5);
        r[A3] += r[A5];
    }
    r[A11] += r[A1];
    gsp_st(c, block + kDestination, 0, r[A11]);
    gsp_st(c, block, 0, r[A1]);
    r[A4] = rd_word(c, block + kSize);
    gsp_sub(c, r[A1], r[A4], 0);
    const bool visible = !native::is_ge(c);
    if (visible) gsp_st(c, block + kSource, 1, r[A3]);
    return finish_block(c, visible);
}

template <bool Opening>
int next_block(gsp_t *c)
{
    return native::call_original(c, move_entry, Opening ? kOpenReturn : kCloseReturn);
}

template <bool Opening>
int slide_blocks(gsp_t *c)
{
    hit(slide);
    c->r[A10] = 14;
    c->r[A2] = native::mov(c, first_block);
    if (Opening) {
        c->r[A0] = 0;
        c->z = 1;
        gsp_st(c, right_edge, 1, 0);
        gsp_st(c, left_edge, 1, 0);
    } else {
        gsp_st(c, right_edge, 1, gsp_ld(c, bottom, 1));
        gsp_st(c, left_edge, 1, gsp_ld(c, top, 1));
    }
    return next_block<Opening>(c);
}

template <bool Opening>
int block_moved(gsp_t *c)
{
    c->r[A2] = gsp_add(c, c->r[A2], kStride, 0);
    if (--c->r[A10]) return next_block<Opening>(c);
    gsp_st(c, bottom, 1, gsp_ld(c, right_edge, 1));
    gsp_st(c, top, 1, gsp_ld(c, left_edge, 1));
    return sleep(c, prcslp, 1, Opening ? kOpenWake : kCloseWake);
}

template <bool Opening>
int slide_wake(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    if (c->r[A8]) return slide_blocks<Opening>(c);
    c->pc = Opening ? kOpenEnd : kCloseEnd;
    return 1;
}
constexpr uint32_t kBlockPalette = 128, kPaletteStride = 64, kDmaPalette = 32;
constexpr uint32_t kAfterImage = 0xff9af9a0u, kAfterSlot = 0xff9afc40u, kAfterGetPalette = 0xff9aa9c0u;
uint32_t initial_table, init_image, palette_slots, get_slot, get_palette;
Probe layout("INIT_BLOC: layout"), image_block("INIT_BLOC_STUFF: image"), new_slot("GET_PAL_BLOC: new palette"),
    existing_slot("GET_PAL_BLOC: reuse"), full_slots("GET_PAL_BLOC: full table");

int return_palette(gsp_t *c)
{
    native::pop_regs(c, {A4, A3, A1});
    return returns(c);
}

int palette_allocated(gsp_t *c)
{
    gsp_st(c, c->r[A4] + kDmaPalette, 0, c->r[A0]);
    c->r[A0] = native::mov(c, c->r[A4]);
    return return_palette(c);
}

int get_palette_slot(gsp_t *c)
{
    auto &r = c->r;
    native::push_regs(c, {A1, A3, A4});
    r[A4] = palette_slots;
    r[A3] = 26;
    do {
        r[A1] = native::mov_ld(c, r[A4], 1);
        if (!r[A1]) {
            hit(new_slot);
            gsp_st(c, r[A4], 1, r[A0]);
            return native::call_original(c, get_palette, kAfterGetPalette);
        }
        if (!gsp_sub(c, r[A1], r[A0], 0)) {
            hit(existing_slot);
            r[A0] = native::mov(c, r[A4]);
            return return_palette(c);
        }
        r[A4] = gsp_add(c, r[A4], kPaletteStride, 0);
    } while (--r[A3]);
    hit(full_slots);  // EMERG_EXIT leaves the requested palette address in A0.
    return return_palette(c);
}

int init_block_image(gsp_t *c)
{
    hit(image_block);
    auto &r = c->r;
    const uint32_t image = r[A1], block = r[A2];
    gsp_st(c, block + kSource, 1, gsp_ld(c, image + eq::sys::ISAG, 1));
    gsp_st(c, block + kUnclippedSource, 1, gsp_ld(c, image + eq::sys::ISAG, 1));
    gsp_st(c, block + kSize, 1, gsp_ld(c, image + eq::sys::ISIZEX, 1));
    const uint32_t format = gsp_sll(c, gsp_ld(c, image + eq::sys::ICTRL, 1), 16);
    gsp_st(c, block, 1, format | 0x80020000u);
    r[A0] = native::mov_ld(c, image + eq::sys::ICMAP, 1);
    native::push_l(c, image);
    return native::call_original(c, get_slot, kAfterSlot);
}

int block_palette_ready(gsp_t *c)
{
    c->r[A1] = native::pop_l(c);
    gsp_st(c, c->r[A2] + kBlockPalette, 1, c->r[A0]);
    return returns(c);
}

int read_initial_image(gsp_t *c)
{
    c->r[A1] = native::mov_ld(c, c->r[A3], 1);
    c->r[A3] += c->fs[1];
    return native::call_original(c, init_image, kAfterImage);
}

int init_blocks(gsp_t *c)
{
    hit(layout);
    c->r[A2] = first_block;
    c->r[A3] = initial_table;
    c->r[A4] = 10;
    return read_initial_image(c);
}

int position_initial_image(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_ld(c, r[A3], 1);
    r[A3] += c->fs[1];
    gsp_st(c, r[A2] + kDestination, 1, r[A0]);
    r[A2] = gsp_add(c, r[A2], kStride, 0);
    if (--r[A4]) return read_initial_image(c);

    // SETUP_LOGOS receives the first free block. Disable the four logos and forty chips before handing it over.
    r[A0] = 0;
    for (unsigned i = 0; i < 44; ++i) {
        gsp_st(c, r[A2] + kSource, 1, 0);
        gsp_st(c, r[A2], 1, 0);
        r[A2] += kStride;
    }
    r[A2] = gsp_sub(c, r[A2], 44 * kStride, 0);
    return returns(c);
}

}  // namespace

bool register_ladder_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    initial_table = s("INIT_BLOC_TAB"); init_image = s("INIT_BLOC_STUFF");
    palette_slots = s("PAL_BLOC_START"); get_slot = s("GET_PAL_BLOC"); get_palette = s("pal_getf");
    first_block = s("PROG_BLOC_START");
    move_entry = s("MOVE_BLOC");
    top = s("TOP_LEFT"); bottom = s("BOT_RIGHT");
    left_edge = s("TOP_LEFT_2"); right_edge = s("BOT_RIGHT_2");
    prcslp = s("PRCSLP");
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {move_entry, move_block, "MOVE_BLOC"}, {s("OPEN_ACROSS_MORE"), slide_blocks<true>, "OPEN_ACROSS_MORE"},
        {s("MOVE_ACROSS_MORE"), slide_blocks<false>, "MOVE_ACROSS_MORE"},
        {s("OPEN_NEXT_BLOC"), next_block<true>, "OPEN_NEXT_BLOC"}, {s("MOVE_NEXT_BLOC"), next_block<false>, "MOVE_NEXT_BLOC"},
        {kOpenReturn, block_moved<true>, "OPEN_NEXT_BLOC: return"}, {kCloseReturn, block_moved<false>, "MOVE_NEXT_BLOC: return"},
        {kOpenWake, slide_wake<true>, "OPEN_ACROSS_MORE: wake"}, {kCloseWake, slide_wake<false>, "MOVE_ACROSS_MORE: wake"},
        {s("INIT_BLOC"), init_blocks, "INIT_BLOC"}, {init_image, init_block_image, "INIT_BLOC_STUFF"},
        {get_slot, get_palette_slot, "GET_PAL_BLOC"}, {kAfterGetPalette, palette_allocated, "GET_PAL_BLOC: allocated"},
        {kAfterSlot, block_palette_ready, "INIT_BLOC_STUFF: palette ready"}, {kAfterImage, position_initial_image, "INIT_BLOC: position"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game
