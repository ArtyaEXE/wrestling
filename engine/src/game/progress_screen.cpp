// PROGRESS.ASM match ladder, SCREEN.ASM line transition and display queue.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {

// Bit offsets in the chip process and its display block.
constexpr uint32_t kBlock = eq::mproc::PDATA + 0x20, kAnimation = eq::mproc::PDATA + 0x40,
                   kDelay = eq::mproc::PDATA + 0x60;
constexpr uint32_t kSource = 0x20, kDestination = 0x40;
uint32_t move_bits_addr, prclsp, sucide;

using native::Probe;
using native::hit;
Probe tick("MOVE_BITS: a tick"), removed("MOVE_BITS: off the bottom"),
    waiting("MOVE_BITS: keep current frame"), advance("MOVE_BITS: the next frame"), jump("MOVE_BITS: animation jump");

void animate_chip(gsp_t *c, uint32_t process, uint32_t block)
{
    const uint32_t remaining = rd_word(c, process + kDelay) - 1;
    if (remaining) {
        hit(waiting);
        wr_word(c, process + kDelay, remaining);
        return;
    }

    hit(advance);
    uint32_t cursor = rd_long(c, process + kAnimation);
    uint32_t delay = rd_word(c, cursor);
    while (static_cast<int32_t>(delay) < 0) {
        hit(jump);
        cursor = rd_long(c, cursor + 16);
        delay = rd_word(c, cursor);
    }
    const uint32_t image = rd_long(c, cursor + 16);
    wr_word(c, process + kDelay, delay);
    wr_long(c, block + kSource, rd_long(c, image + eq::sys::ISAG));
    wr_long(c, process + kAnimation, cursor + 48);
}

int move_bits(gsp_t *c)
{
    hit(tick);
    const uint32_t process = c->r[A13];
    const uint32_t block = rd_long(c, process + kBlock);
    // CREATE_BITS gives the process Y, Y velocity, X, X velocity in A8..A11 (16.16).
    c->r[A9] += eq::game::GRAVITY - 0x3000;
    c->r[A8] += c->r[A9];
    if (static_cast<int32_t>(c->r[A8]) >= (255 << 16)) {
        hit(removed);
        c->r[A0] = 0;
        wr_long(c, block + kSource, 0);
        return die(c, sucide);
    }
    c->r[A10] += c->r[A11];
    wr_long(c, block + kDestination, (c->r[A8] & 0xffff0000u) | (c->r[A10] >> 16));
    animate_chip(c, process, block);

    // SLOOP hands the wake address to PRCLSP in A7 without pushing a return address.
    c->r[A0] = 1;
    c->r[A7] = move_bits_addr;
    c->pc = prclsp;
    return 1;
}

struct {
    uint32_t first, table, random, getprc, palette;
} sparks;
constexpr uint32_t kBurstY = 0xff9abd00u, kBurstYVelocity = 0xff9abda0u, kBurstXVelocity = 0xff9abe50u,
                   kChipProcess = 0xff9abf00u, kChipChoice = 0xff9abfa0u, kChipPalette = 0xff9ac050u;
Probe burst("CREATE_BITS: burst"), next_group("CREATE_BITS: new group height"), made_chip("CREATE_BITS: initialized chip");

int choose_vertical_velocity(gsp_t *c)
{
    native::push_l(c, c->r[A10]); // A10 becomes the child's 16.16 X coordinate across GETPRC.
    c->r[A0] = native::mov(c, 0x58000);
    return native::call_original(c, sparks.random, kBurstYVelocity);
}

int next_chip(gsp_t *c)
{
    c->r[A1] = c->r[A10] & 3;
    if (c->r[A1]) return choose_vertical_velocity(c);
    hit(next_group);
    c->r[A0] = c->r[GSP_B(3)];
    c->r[GSP_B(3)] = gsp_add(c, c->r[GSP_B(3)], 20, 0);
    return native::call_original(c, sparks.random, kBurstY);
}

int create_bits(gsp_t *c)
{
    hit(burst);
    c->r[A10] = 40;
    c->r[A2] = sparks.first;
    c->r[A3] = 0x80020000u;
    c->r[A5] = 200;
    c->r[GSP_B(3)] = 40;
    return next_chip(c);
}

int set_group_height(gsp_t *c)
{
    c->r[A8] = c->r[A0] = gsp_sll(c, c->r[A0], 16);
    c->r[A5] = (c->r[A5] & 0xffffu) | (c->r[A8] & 0xffff0000u);
    return choose_vertical_velocity(c);
}

int choose_horizontal_velocity(gsp_t *c)
{
    c->r[A9] = gsp_sub(c, 0, c->r[A0], 0);
    c->r[A10] = 200u << 16;
    c->r[A0] = native::mov(c, 0x80000);
    return native::call_original(c, sparks.random, kBurstXVelocity);
}

int spawn_chip(gsp_t *c)
{
    c->r[A11] = c->r[A0] = gsp_sub(c, c->r[A0], 0x40000, 0);
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, move_bits_addr);
    return native::call_original(c, sparks.getprc, kChipProcess);
}

int choose_chip_image(gsp_t *c)
{
    gsp_st(c, c->r[A0] + kBlock, 1, c->r[A2]);
    native::push_l(c, c->r[A0]);
    gsp_st(c, c->r[A2] + kDestination, 1, c->r[A5]);
    c->r[A0] = native::mov(c, 13);
    return native::call_original(c, sparks.random, kChipChoice);
}

int find_chip_palette(gsp_t *c)
{
    const auto entry = gsp_add(c, c->r[A0] << 7, sparks.table, 0);
    c->r[A1] = gsp_ld(c, entry, 1);
    native::push_l(c, entry);
    c->r[A0] = native::mov_ld(c, entry + 64, 1);
    return native::call_original(c, sparks.palette, kChipPalette);
}

int finish_chip(gsp_t *c)
{
    hit(made_chip);
    auto &r = c->r;
    const auto block = r[A2], image = r[A1];
    gsp_st(c, block + 128, 1, r[A0]);
    r[A0] = native::pop_l(c);
    gsp_st(c, block + kSource, 1, gsp_ld(c, image + eq::sys::ISAG, 1));
    gsp_st(c, block + 96, 1, gsp_ld(c, image + eq::sys::ISIZEX, 1));
    r[A6] = (rd_word(c, image + eq::sys::ICTRL) << 16) | r[A3];
    gsp_st(c, block, 1, r[A6]);
    r[A1] = native::pop_l(c);
    gsp_st(c, r[A1] + kAnimation, 1, gsp_ld(c, r[A0] + 32, 1));
    r[A0] = 2;
    gsp_st(c, r[A1] + kDelay, 0, r[A0]);
    r[A2] += 192;
    r[A10] = native::pop_l(c);
    r[A10] = gsp_sub(c, r[A10], 1, 0);
    return r[A10] ? next_chip(c) : returns(c);
}

// The display interrupt consumes six longwords per image from the opposite end of the queue.
constexpr int kPageOffset = GSP_B(2), kDmaStatus = GSP_B(11), kQueued = GSP_B(13);
constexpr uint32_t kDmaInterruptEnable = 0xC0000111u;
uint32_t blocks, shake, dma_entry, dma_resume, ignore_block;

Probe submitted("dma_it_out"), started("dma_it_out: DMA started (trap 1)"),
    queued("dma_it_out: already queued"), busy("dma_it_out: DMA busy"), drained("dma_it_out: negative count"),
    empty("BLAST_OUT_PROGRESS_TRANS: empty source"), hidden("BLAST_OUT_PROGRESS_TRANS: hidden block"),
    emitted("BLAST_OUT_PROGRESS_TRANS: a block out");

int finish_dma(gsp_t *c)
{
    c->st_rest |= GSP_ST_IE;
    return returns(c);
}

int dma_it_out(gsp_t *c)
{
    hit(submitted);
    c->r[A1] = c->r[kPageOffset];
    c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
    for (int r : {A5, A8, A9, A10, A11, A12}) {
        c->r[A4] -= 32;
        wr_long(c, c->r[A4], c->r[r]);
    }
    c->r[kQueued] = gsp_add(c, c->r[kQueued], 1, 0);
    if (native::is_gt(c)) {
        hit(queued);
        return returns(c);
    }

    c->st_rest &= ~GSP_ST_IE;
    c->fs[0] = 1;
    c->fe[0] = 0;
    c->r[A1] = 1;
    gsp_st(c, kDmaInterruptEnable, 0, c->r[A1]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[B0] = native::mov_ld(c, c->r[kDmaStatus], 0);
    if (c->n) {
        hit(busy);
        return finish_dma(c);
    }
    native::mov(c, c->r[kQueued]);
    if (c->n) {
        hit(drained);
        return finish_dma(c);
    }
    hit(started);
    gsp_trap(c, 1, dma_resume);
    return 1;
}

int scan_blocks(gsp_t *c)
{
    do {
        // Control, source, destination, size, palette pointer, then the saved unmodified source.
        for (int r : {A12, A11, A10, A9, A8}) {
            c->r[r] = rd_long(c, c->r[A2]);
            c->r[A2] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], 32, 0);
        if (!native::mov(c, c->r[A11])) {
            hit(empty);
        } else if (static_cast<int32_t>(native::mov(c, c->r[A12])) >= 0) {
            hit(hidden);
        } else {
            hit(emitted);
            c->r[A1] = native::mov_ld(c, shake, 1);
            c->r[A10] = gsp_add(c, c->r[A10], c->r[A1], 0);
            c->r[A8] = native::mov_ld(c, c->r[A8] + 0x20, 0);
            return native::call_original(c, dma_entry, ignore_block);
        }
    } while (--c->r[A0]);
    return returns(c);
}

int next_block(gsp_t *c)
{
    return --c->r[A0] ? scan_blocks(c) : returns(c);
}

int blast_progress(gsp_t *c)
{
    c->r[A0] = 14 + 40;  // Fixed ladder blocks followed by flying chips.
    c->r[A5] = 0x01000100u;
    c->r[A2] = blocks;
    return scan_blocks(c);
}

// SCREEN.ASM line transition. Each table entry holds a 16.16 X position and visible width.
constexpr uint32_t kLineWidth = 400, kLineHeight = 43;
struct {
    uint32_t start, first, palette, image1, image2, display, after_display, after_dma;
} line;

Probe line_frame("LINES: six bars"), bar_empty("DISPLAY_LINE: zero width"),
    bar_negative("DISPLAY_LINE: negative width"), bar_draw("DISPLAY_LINE: submitted"),
    bar_shift("DISPLAY_LINE: advance source"), bar_keep("DISPLAY_LINE: keep source");

int finish_line(gsp_t *c)
{
    c->r[A14] = gsp_add(c, c->r[A14], kLineHeight << 16, 0);
    return returns(c);
}

int display_line(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t image = (r[A2] & 1) ? line.image2 : line.image1;
    r[A11] = gsp_ld(c, image + eq::sys::ISAG, 1);
    const uint32_t x = gsp_ld(c, r[A3], 1) >> 16;
    r[A3] += c->fs[1];
    r[A10] = (r[A14] & 0xffff0000u) | x;
    const int32_t width = static_cast<int32_t>(gsp_ld(c, r[A3], 1)) >> 16;
    r[A3] += c->fs[1];
    r[A0] = static_cast<uint32_t>(width);
    if (width <= 0) {
        hit(width == 0 ? bar_empty : bar_negative);
        return finish_line(c);
    }

    hit(bar_draw);
    const uint32_t clipped = kLineWidth - r[A0];
    r[A1] = clipped;
    r[A12] = (r[A12] & 0xffff0000u) | (clipped & 0xffffu);
    r[A0] = gsp_ld(c, line.start, 1);
    // The alternate table starts one entry later, reversing which end of the image is clipped.
    uint32_t side = r[A2];
    if (gsp_sub(c, r[A0], line.first, 0)) side = gsp_sub(c, side, 1, 0);
    r[A6] = gsp_srl(c, side, 1);
    if ((side & 1) == 0) {
        hit(bar_shift);
        r[A1] = clipped << 2;
        r[A6] = clipped + r[A1];  // Five source bits per clipped pixel.
        r[A11] = gsp_add(c, r[A11], r[A6], 0);
    } else {
        hit(bar_keep);
    }
    return native::call_original(c, dma_entry, line.after_dma);
}

int lines(gsp_t *c)
{
    hit(line_frame);
    auto &r = c->r;
    r[A5] = 0x01000100u;
    r[A8] = rd_word(c, line.palette);
    r[A9] = (kLineHeight << 16) | kLineWidth;
    r[A12] = 0xd0020000u;
    r[A14] = 0;
    r[A3] = native::mov_ld(c, line.start, 1);
    r[A2] = 6;
    return native::call_original(c, line.display, line.after_display);
}

int after_display_line(gsp_t *c)
{
    if (--c->r[A2] == 0) return returns(c);
    return native::call_original(c, line.display, line.after_display);
}

// MOVE_LINE keeps the remaining ticks, table cursor, bar index and signed 16.16 step in A8..A11.
constexpr uint32_t kExpandWake = 0xff9a8d60u;  // The instruction after SLEEPK 1.
uint32_t which_way, top_left, bot_right, prcslp;
Probe moving_bar("MOVE_LINE: a bar"), moving_edge("MOVE_LINE: start edge"), solid_bar("MOVE_LINE: the bar solid"),
    cleared_bar("MOVE_LINE: cleared width"), expand_tick("EXPAND_LINE: a tick"), move_x("EXPAND_LINE: move X");

void set_line_edge(gsp_t *c, bool starting)
{
    auto &r = c->r;
    const uint32_t index = r[A10] - (starting ? 1u : 0u);
    r[A7] = kLineHeight * gsp_sext(index, c->fs[1]);
    r[A0] = native::mov_ld(c, which_way, 0);
    const bool upward = static_cast<int32_t>(r[A0]) < 0;
    if (upward) r[A7] = gsp_add(c, r[A7], kLineHeight, 0);
    if (starting == upward) {
        r[A0] = gsp_sub(c, 0, (254u - r[A7]) << 16, 0);
        gsp_st(c, bot_right, 1, r[A0]);
    } else {
        r[A7] = gsp_sll(c, r[A7], 16);
        gsp_st(c, top_left, 1, r[A7]);
    }
}

int expand_width(gsp_t *c)
{
    const uint32_t width = c->r[A9] + 32;
    gsp_st(c, width, 1, gsp_add(c, gsp_ld(c, width, 1), c->r[A11], 0));
    return sleep(c, prcslp, 1, kExpandWake);
}

int expand_line(gsp_t *c)
{
    hit(expand_tick);
    if (c->r[A10] & 1) {
        hit(move_x);
        const uint32_t x = c->r[A9];
        gsp_st(c, x, 1, gsp_ld(c, x, 1) - c->r[A11]);
    }
    return expand_width(c);
}

int move_line(gsp_t *c)
{
    hit(moving_bar);
    if (static_cast<int32_t>(c->r[A11]) < 0) {
        hit(moving_edge);
        set_line_edge(c, true);
    } else {
        --c->r[A10];
    }
    c->r[A9] = line.first + (c->r[A10] << 6);
    return expand_line(c);
}

int wake_line(gsp_t *c)
{
    auto &r = c->r;
    if (--r[A8]) return expand_line(c);
    if (static_cast<int32_t>(native::mov(c, r[A11])) < 0) {
        hit(cleared_bar);
        r[A0] = 0;
        c->z = 1;
        gsp_st(c, r[A9] + 32, 1, 0);
    } else {
        hit(solid_bar);
        gsp_st(c, r[A9], 1, 0);
        gsp_st(c, r[A9] + 32, 1, kLineWidth << 16);
        set_line_edge(c, false);
    }
    return die(c, sucide);
}

// PROGRESS.ASM screen effects. SHAKE_TABLE alternates a packed XY offset and a delay in ticks.
constexpr uint32_t kShakeWake = 0xff9ab7f0u;
uint32_t shake_table, set_images, flash_entry, flash_process, refresh, update_background, create_process, after_flash;
Probe shake_step("SHAKE_MY_WORLD: a step"), shake_done("SHAKE_MY_WORLD: end"),
    refresh_tick("DO_SET_IMAGE_AND_FLASH: tick"), create_flash("SET_IMAGE_AND_FLASH: create flash"),
    skip_flash("SET_IMAGE_AND_FLASH: skip flash");

int shake_next(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = native::mov_ld(c, r[A8], 1);
    r[A8] += c->fs[1];
    gsp_st(c, shake, 1, r[A1]);
    if (!r[A1]) {
        hit(shake_done);
        return die(c, sucide);
    }
    hit(shake_step);
    const uint32_t delay = native::mov_ld(c, r[A8], 1);
    r[A8] += c->fs[1];
    return sleep(c, prcslp, delay, kShakeWake);
}

int shake_world(gsp_t *c)
{
    c->r[A8] = shake_table;
    return shake_next(c);
}

int set_image_and_flash(gsp_t *c)
{
    return native::call_original(c, set_images, flash_entry + 48);
}

int image_ready(gsp_t *c)
{
    // HCOUNT supplies one sample per image update, including updates that skip the flash.
    c->r[A0] = native::in_word(c, native::kInHcount, 0xc00001c0u) & 3u;
    c->z = c->r[A0] == 0;
    if (!c->z) {
        hit(skip_flash);
        return returns(c);
    }
    hit(create_flash);
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, flash_process);
    return native::call_original(c, create_process, after_flash);
}

int refresh_images(gsp_t *c)
{
    hit(refresh_tick);
    return native::call_original(c, update_background, refresh + 48);
}

int background_ready(gsp_t *c)
{
    return native::call_original(c, flash_entry, refresh + 96);
}

int sleep_after_refresh(gsp_t *c)
{
    c->r[A0] = 1;  // SLOOP uses PRCLSP with the wake address in A7.
    c->r[A7] = native::mov(c, refresh);
    c->pc = prclsp;
    return 1;
}

// LOOK_FOR_PALS selects a ring skirt palette from presses of the active-low block button during the wipe.
uint32_t switch_addr, skirt_palette, skirt_table;
constexpr uint32_t kDownWake = 0xff9c2790u, kUpWake = 0xff9c28a0u;
Probe palette_tick("LOOK_FOR_PALS: a tick"), counted_press("LOOK_FOR_PALS: press"),
    released("LOOK_FOR_PALS: release"), selected("LOOK_FOR_PALS: selected");

bool switch_bit_set(gsp_t *c)
{
    const uint32_t address = gsp_ld(c, switch_addr, 1);
    c->r[A0] = native::in_word(c, native::kInSwitch, address) & 0x20u;
    c->z = c->r[A0] == 0;
    return !c->z;
}

template <bool High>
int wait_for_button(gsp_t *c)
{
    return sleep(c, prcslp, 1, High ? kDownWake : kUpWake);
}

int look_for_pals(gsp_t *c)
{
    c->r[A10] = 0;
    gsp_st(c, skirt_palette, 0, 0);
    c->r[A8] = 30;
    return switch_bit_set(c) ? wait_for_button<true>(c) : wait_for_button<false>(c);
}

int select_skirt(gsp_t *c)
{
    hit(selected);
    c->r[A10] = gsp_add(c, (c->r[A10] & 7u) << 4, skirt_table, 0);
    c->r[A0] = native::mov_ld(c, c->r[A10], 0);
    gsp_st(c, skirt_palette, 0, c->r[A0]);
    return die(c, sucide);
}

template <bool WasHigh>
int palette_wake(gsp_t *c)
{
    hit(palette_tick);
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    const bool high_now = switch_bit_set(c);
    // A change goes directly to the other wait, even on the tick when the counter reaches zero.
    if (high_now != WasHigh) {
        if (WasHigh) {
            hit(counted_press);
            c->r[A10] = gsp_add(c, c->r[A10], 1, 0);
        } else {
            hit(released);
        }
        return wait_for_button<!WasHigh>(c);
    }
    native::mov(c, c->r[A8]);
    return native::is_p(c) ? wait_for_button<WasHigh>(c) : select_skirt(c);
}

}  // namespace

bool register_ladder(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    move_bits_addr = s("MOVE_BITS");
    prclsp = s("PRCLSP");
    sucide = s("SUCIDE");
    blocks = s("PROG_BLOC_START");
    sparks = {blocks + 14 * 192, s("RANDOM_SPARK_TAB"), s("RNDRNG0"), s("GETPRC"), s("GET_PAL_BLOC")};
    shake = s("SCREEN_SHAKE");
    dma_entry = s("dma_it_out");
    dma_resume = s("#dmaok");
    ignore_block = s("IGNORE_BLOCK");
    which_way = s("WHICH_WAY");
    top_left = s("TOP_LEFT");
    bot_right = s("BOT_RIGHT");
    prcslp = s("PRCSLP");
    switch_addr = s("_switch_addr");
    skirt_palette = s("WHICH_SKIRT_PAL");
    skirt_table = s("WHICH_SKIRT_PALLETE");
    shake_table = s("SHAKE_TABLE");
    set_images = s("set_images");
    flash_entry = s("SET_IMAGE_AND_FLASH");
    flash_process = s("RANDOM_FLASHES");
    refresh = s("DO_SET_IMAGE_AND_FLASH");
    update_background = s("BGND_UD1");
    create_process = s("GETPRC");
    after_flash = s("NO_CREATE_RANDOM");
    line = {s("LINE_START"), s("LINE_1"), s("which_pal"), s("HORZTRN1"), s("HORZTRN2"),
            s("DISPLAY_LINE"), s("DO_NEXT_LINE") + 32, s("NO_DISPLAY_LINE")};  // CALLR occupies 32 bits.
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"CREATE_BITS", create_bits}, {"MOVE_BITS", move_bits}, {"BLAST_OUT_PROGRESS_TRANS", blast_progress},
        {"BLAST_NEXT_BLOC", scan_blocks}, {"IGNORE_BLOCK", next_block},
        {"dma_it_out", dma_it_out}, {"#dmaok", finish_dma}, {"DUMRETS", returns},
        {"LINES", lines}, {"DISPLAY_LINE", display_line}, {"NO_DISPLAY_LINE", finish_line},
        {"MOVE_LINE", move_line}, {"EXPAND_LINE", expand_line}, {"NO_MOVE_LINE_X", expand_width},
        {"SHAKE_MY_WORLD", shake_world}, {"SHAKE_IT_BABY", shake_next},
        {"SET_IMAGE_AND_FLASH", set_image_and_flash}, {"DO_SET_IMAGE_AND_FLASH", refresh_images},
        {"LOOK_FOR_PALS", look_for_pals}, {"EXIT_LOOK_FOR_PALS", select_skirt},
        {"CHECK_BUT_DOWN", wait_for_button<true>}, {"CHECK_BUT_UP", wait_for_button<false>}
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : entries) {
        const uint32_t address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register(address, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    struct Resume { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Resume resumes[] = {
        {kBurstY, set_group_height, "CREATE_BITS: group height"}, {kBurstYVelocity, choose_horizontal_velocity, "CREATE_BITS: Y velocity"},
        {kBurstXVelocity, spawn_chip, "CREATE_BITS: X velocity"}, {kChipProcess, choose_chip_image, "CREATE_BITS: process allocated"},
        {kChipChoice, find_chip_palette, "CREATE_BITS: choose palette"}, {kChipPalette, finish_chip, "CREATE_BITS: finish chip"},
        {line.after_display, after_display_line, "LINES: return from DISPLAY_LINE"},
        {kExpandWake, wake_line, "EXPAND_LINE: wake"}, {kShakeWake, shake_next, "SHAKE_MY_WORLD: wake"},
        {flash_entry + 48, image_ready, "SET_IMAGE_AND_FLASH: image ready"},
        {refresh + 48, background_ready, "DO_SET_IMAGE_AND_FLASH: background ready"},
        {refresh + 96, sleep_after_refresh, "DO_SET_IMAGE_AND_FLASH: sleep"},
        {kDownWake, palette_wake<true>, "CHECK_BUT_DOWN: wake"}, {kUpWake, palette_wake<false>, "CHECK_BUT_UP: wake"}
    };
    for (const auto &[addr, fn, name] : resumes) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game
