// PROGRESS.ASM: the match ladder doors, block images, palettes and scrolling.
#include <utility>
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kSource = 32, kDestination = 64, kSize = 96, kUnclippedSource = 160, kStride = 192;
uint32_t first_block, move_entry, top, bottom, left_edge, right_edge, prcslp;
constexpr uint32_t kOpenReturn = 0xff9aac20u, kOpenWake = 0xff9aad30u, kOpenEnd = 0xff9aad50u;
using native::hit;
using native::Probe;
Probe no_source("MOVE_BLOC: empty"), left("MOVE_BLOC: left half"), right("MOVE_BLOC: right half"),
    clipped("MOVE_BLOC: clip left source"), shown("MOVE_BLOC: visible"), hidden("MOVE_BLOC: hidden"),
    slide("progress screen: blocks slide (a tick)");

void finish_block(gsp_t *c, bool visible)
{
    auto &r = c->r;
    r[A1] = rd_long(c, r[A2]);
    c->n = r[A1] >> 31;
    c->v = 0;
    if (visible) {
        hit(shown);
        r[A1] |= 0x80000000u;
    } else {
        hit(hidden);
        r[A1] &= 0x7fffffffu;
        c->c = 0;  // SLL 1 followed by SRL 1.
    }
    c->z = r[A1] == 0;
    wr_long(c, r[A2], r[A1]);
}

void move_block(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t block = r[A2];
    r[A0] = rd_long(c, block + kSource);
    if (!r[A0]) {
        hit(no_source);
        c->n = c->v = 0;
        c->z = 1;
        return;
    }
    const uint32_t x = rd_word(c, block + kDestination);
    if (static_cast<int32_t>(x) >= 200) {
        hit(right);
        r[A0] = x - r[A9];
        wr_word(c, block + kDestination, r[A0]);
        const uint32_t edge = r[A0] - 400;
        if (static_cast<int32_t>(rd_word(c, right_edge)) > static_cast<int32_t>(edge))
            wr_word(c, right_edge, edge);
        r[A3] = rd_word(c, block + kSize) + edge;
        const uint32_t excess = static_cast<int32_t>(r[A3]) < 0 ? 0 : r[A3];
        wr_word(c, block, excess);
        c->c = r[A0] < 399; // MOVE_BLOC also has callers that read the comparison flags.
        return finish_block(c, static_cast<int32_t>(r[A0]) <= 399);
    }

    hit(left);
    // The low control word records the previous clip. Undo it before applying this frame's step.
    r[A0] = x - rd_word(c, block) + r[A9];
    r[A11] = r[A0];
    const uint32_t far_edge = rd_word(c, block + kSize) + r[A0];
    if (static_cast<int32_t>(rd_word(c, left_edge)) < static_cast<int32_t>(far_edge))
        wr_word(c, left_edge, far_edge);
    r[A3] = rd_long(c, block + kUnclippedSource);
    r[A1] = 0;
    if (static_cast<int32_t>(r[A0]) < 0) {
        hit(clipped);
        r[A0] = 0u - r[A0];
        r[A1] = r[A0];
        r[A5] = r[A1] * ((rd_word(c, block + 16) >> 12) & 7);
        r[A3] += r[A5];
    }
    r[A11] += r[A1];
    wr_word(c, block + kDestination, r[A11]);
    wr_word(c, block, r[A1]);
    r[A4] = rd_word(c, block + kSize);
    c->c = r[A1] < r[A4];
    const bool visible = static_cast<int32_t>(r[A1]) < static_cast<int32_t>(r[A4]);
    if (visible) wr_long(c, block + kSource, r[A3]);
    return finish_block(c, visible);
}

int next_block(gsp_t *c)
{
    return native::call_original(c, move_entry, kOpenReturn);
}

int slide_blocks(gsp_t *c)
{
    hit(slide);
    c->r[A10] = 14;
    c->r[A2] = native::mov(c, first_block);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, right_edge, 1, 0);
    gsp_st(c, left_edge, 1, 0);
    return next_block(c);
}

int block_moved(gsp_t *c)
{
    c->r[A2] = gsp_add(c, c->r[A2], kStride, 0);
    if (--c->r[A10]) return next_block(c);
    gsp_st(c, bottom, 1, gsp_ld(c, right_edge, 1));
    gsp_st(c, top, 1, gsp_ld(c, left_edge, 1));
    return sleep(c, prcslp, 1, kOpenWake);
}

int slide_wake(gsp_t *c)
{
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    if (c->r[A8]) return slide_blocks(c);
    c->pc = kOpenEnd;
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

struct {
    uint32_t sound, speed, delay, display, idle, renderer, ignore, shake, watch_pal, powerup, getprc,
             blocks, logos, buttons, chips, shaker, close, powers, slide_wake, finish_wake, scroll_return;
} door;
constexpr uint32_t kOpenedSound = 0xff9aaad0u, kOpened = 0xff9aad90u;
constexpr uint32_t kNormalDelay = 20, kFastDelay = 200 / kNormalDelay;
Probe start_open("OPEN_PROGRESS_SCREEN: open"), start_close("CLOSE_PROGRESS_SCREEN: close"),
    fast("CLOSE_PROGRESS_SCREEN: fast"), impact("CLOSE_PROGRESS_SCREEN: chips and shake");

int reset_renderer(gsp_t *c)
{
    c->r[A0] = native::mov(c, door.renderer);
    gsp_st(c, door.display, 1, c->r[A0]);
    return returns(c);
}

int open_screen(gsp_t *c)
{
    hit(start_open);
    c->r[A0] = 16;
    return native::call_original(c, door.sound, kOpenedSound);
}

int start_opening_slide(gsp_t *c)
{
    c->r[A8] = rd_word(c, door.delay);
    c->r[A9] = gsp_sub(c, 0, rd_word(c, door.speed), 0);
    return slide_blocks(c);
}

int open_last_tick(gsp_t *c)
{
    return sleep(c, prcslp, 1, kOpened);
}

int return_to_process(gsp_t *c, uint32_t following_pc)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = following_pc;
    return 1;
}

int finish_open(gsp_t *c)
{
    c->r[A1] = native::mov(c, door.idle);
    gsp_st(c, door.display, 1, c->r[A1]);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, top, 1, 0);
    gsp_st(c, bottom, 1, 0);
    gsp_st(c, door.ignore, 0, 0);
    return return_to_process(c, door.close);
}

// A8 and A9 are the slide count and speed retained by the scheduler across each tick.
int close_slide(gsp_t *c)
{
    hit(slide);
    wr_long(c, right_edge, rd_long(c, bottom));
    wr_long(c, left_edge, rd_long(c, top));
    for (unsigned index = 0; index < 14; ++index) {
        c->r[A2] = first_block + index * kStride;
        move_block(c);
    }
    c->r[A10] = 0; // The scheduler saves the exhausted block count with A8, A9 and A11.
    wr_long(c, bottom, rd_long(c, right_edge));
    wr_long(c, top, rd_long(c, left_edge));
    return sleep(c, prcslp, 1, door.slide_wake);
}

int close_screen(gsp_t *c)
{
    hit(start_close);
    if (!create(c, door.getprc, 0, door.watch_pal) ||
        !create(c, door.getprc, eq::game::PU_CHECK_PID, door.powerup)) return 1;
    wr_long(c, door.shake, 0);
    wr_long(c, door.display, door.renderer);
    for (unsigned i = 0; i < 26; ++i) wr_long(c, palette_slots + i * kPaletteStride, 0);
    wr_word(c, door.ignore, 1);
    // INIT_BLOC returns the first logo slot in A2.
    if (!call(c, door.blocks) || !call(c, door.logos) ||
        !call(c, door.sound, {{A0, 0x35}}) || !call(c, door.buttons)) return 1;
    const bool accelerated = c->r[A0] != 0;
    if (accelerated) hit(fast);
    c->r[A8] = accelerated ? kFastDelay : kNormalDelay;
    c->r[A9] = accelerated ? kNormalDelay : kFastDelay;
    wr_word(c, door.delay, c->r[A8]);
    wr_word(c, door.speed, c->r[A9]);
    return close_slide(c);
}

int wait_for_powers(gsp_t *c)
{
    return sleep(c, prcslp, 10, door.finish_wake);
}

int close_slide_wake(gsp_t *c)
{
    if (--c->r[A8]) return close_slide(c);
    if (!call(c, door.sound, {{A0, 0xa5}})) return 1;
    if (rd_word(c, door.delay) == kFastDelay) return wait_for_powers(c);
    hit(impact);
    if (!call(c, door.chips) || !create(c, door.getprc, 0, door.shaker)) return 1;
    return sleep(c, prcslp, 59, door.powers);
}

int finish_close(gsp_t *c)
{
    // RETP uses the caller stored on this process's A12, including in older snapshots.
    return_to_process(c, door.shaker);
    if (c->pc == door.scroll_return) return finish_ladder_scroll(c);
    return 1; // attract and select have their own process callers
}

}  // namespace

int close_ladder_from_scroll(gsp_t *c)
{
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], door.scroll_return);
    return close_screen(c);
}

bool register_ladder_blocks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    door = {s("triple_sound"), s("WHAT_SPEED"), s("WHAT_DELAY"), s("WHICH_SCREEN"), s("DUMRETS"),
            s("BLAST_OUT_PROGRESS_TRANS"), s("IGNORE_SPECIAL"), s("SCREEN_SHAKE"), s("LOOK_FOR_PALS"),
            s("powerup_check"), s("GETPRC"), s("INIT_BLOC"), s("SETUP_LOGOS"), s("get_all_buttons_cur2"),
            s("CREATE_BITS"), s("SHAKE_MY_WORLD"), s("CLOSE_PROGRESS_SCREEN"), s("JUST_LOOK_FOR_POWERS"),
            s("PROGRESS::MOVE_NEXT_BLOC.wake1"), s("PROGRESS::JUST_LOOK_FOR_POWERS.wake"), s("EXIT_PROGRESS") + 112};
    // The JSRP occupies 112 bits. CALLA del_progress_icon and RETP occupy the remaining 96.
    if (door.scroll_return + 96 != s("WHICH_MUSIC")) {
        error = "unexpected layout of the EXIT_PROGRESS process return";
        return false;
    }
    initial_table = s("INIT_BLOC_TAB"); init_image = s("INIT_BLOC_STUFF");
    palette_slots = s("PAL_BLOC_START"); get_slot = s("GET_PAL_BLOC"); get_palette = s("pal_getf");
    first_block = s("PROG_BLOC_START");
    move_entry = s("MOVE_BLOC");
    top = s("TOP_LEFT"); bottom = s("BOT_RIGHT");
    left_edge = s("TOP_LEFT_2"); right_edge = s("BOT_RIGHT_2");
    prcslp = s("PRCSLP");
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("RESETUP_PROGRESS"), reset_renderer, "RESETUP_PROGRESS"},
        {s("OPEN_PROGRESS_SCREEN"), open_screen, "OPEN_PROGRESS_SCREEN"}, {door.close, close_screen, "CLOSE_PROGRESS_SCREEN"},
        {kOpenedSound, start_opening_slide, "OPEN_PROGRESS_SCREEN: sound played"},
        {kOpenEnd, open_last_tick, "OPEN_PROGRESS_SCREEN: last tick"}, {kOpened, finish_open, "OPEN_PROGRESS_SCREEN: return"},
        {door.slide_wake, close_slide_wake, "CLOSE_PROGRESS_SCREEN: slide wake"},
        {door.powers, wait_for_powers, "JUST_LOOK_FOR_POWERS"},
        {door.finish_wake, finish_close, "CLOSE_PROGRESS_SCREEN: return"},
        {move_entry, [](gsp_t *c) { move_block(c); return returns(c); }, "MOVE_BLOC"},
        {s("OPEN_ACROSS_MORE"), slide_blocks, "OPEN_ACROSS_MORE"}, {s("OPEN_NEXT_BLOC"), next_block, "OPEN_NEXT_BLOC"},
        {kOpenReturn, block_moved, "OPEN_NEXT_BLOC: return"}, {kOpenWake, slide_wake, "OPEN_ACROSS_MORE: wake"},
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
