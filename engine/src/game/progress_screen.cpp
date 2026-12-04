// PROGRESS.ASM match ladder, SCREEN.ASM line transition and display queue.
#include "game/background.h"
#include "game/display.h"
#include "game/wrestler_sprites.h"
#include "game/mproc.h"
#include "game/progress_ladder.h"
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
    auto motion = c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c) ? load_process_locals(c, process) :
                      ProcessLocals{c->r[A8], c->r[A9], c->r[A10], c->r[A11]};
    motion.a9 += eq::game::GRAVITY - 0x3000;
    motion.a8 += motion.a9;
    if (static_cast<int32_t>(motion.a8) >= (255 << 16)) {
        hit(removed);
        publish_process_locals(c, motion);
        c->r[A0] = 0;
        wr_long(c, block + kSource, 0);
        return die(c, sucide);
    }
    motion.a10 += motion.a11;
    wr_long(c, block + kDestination, (motion.a8 & ~0xffffu) | (motion.a10 >> 16));
    animate_chip(c, process, block);
    publish_process_locals(c, motion);
    return sleep(c, LoopSleep{prclsp}, 1, move_bits_addr);
}

struct { uint32_t first, table; } sparks;
Probe burst("CREATE_BITS: burst"), next_group("CREATE_BITS: new group height"), made_chip("CREATE_BITS: initialized chip"),
    direct_burst("progress screen: spawned debris directly");

uint32_t chip_random(gsp_t *c, uint32_t limit)
{
    return draw_zero_to(c, limit);
}

void write_chip_appearance(gsp_t *c, uint32_t block, uint32_t child, uint32_t entry, uint32_t image, uint32_t palette)
{
    wr_long(c, block + 128, palette);
    wr_long(c, block + kSource, rd_long(c, image + eq::sys::ISAG));
    wr_long(c, block + 96, rd_long(c, image + eq::sys::ISIZEX));
    wr_long(c, block, (rd_word(c, image + eq::sys::ICTRL) << 16) | 0x80020000u);
    wr_long(c, child + kAnimation, rd_long(c, entry + 32));
    wr_word(c, child + kDelay, 2);
    hit(made_chip);
}
} // namespace

bool create_ladder_chips(gsp_t *c)
{
    hit(burst);
    uint32_t height_limit = 40;
    auto block = sparks.first;
    for (unsigned remaining = 40; remaining; --remaining, block += 192) {
        if ((remaining & 3u) == 0) {
            hit(next_group);
            c->r[A8] = chip_random(c, height_limit) << 16;
            height_limit += 20;
        }
        // The saved count, process pointer and table entry change the SP mixed into RNDRNG0.
        Frame saved_count(c);
        c->r[A9] = 0u - chip_random(c, 0x58000);
        c->r[A10] = 200u << 16;
        c->r[A11] = chip_random(c, 0x80000) - 0x40000;
        if (!create(c, 0, move_bits_addr)) return false;
        const auto child = c->r[A0];
        wr_long(c, child + kBlock, block);
        wr_long(c, block + kDestination, c->r[A8] | 200u);

        Frame saved_child(c);
        const auto entry = sparks.table + (chip_random(c, 13) << 7);
        const auto image = rd_long(c, entry);
        c->r[A0] = rd_long(c, entry + 64);
        {
            Frame saved_entry(c), palette_call(c);
            if (!get_ladder_palette_slot(c)) return false;
        }
        write_chip_appearance(c, block, child, entry, image, c->r[A0]);
    }
    c->r[A10] = 0; // Inherited by the screen-shake process created immediately after the burst.
    return true;
}

std::optional<bool> try_create_ladder_chips(gsp_t *c, uint32_t parent, uint32_t shaker)
{
    constexpr unsigned chips = 40;
    // Reserve capacity for the complete burst and the following shaker before changing the game state.
    if (!can_spawn_processes(c, move_bits_addr, chips + 1) || !can_spawn_processes(c, shaker, 1)) return std::nullopt;

    hit(burst);
    hit(direct_burst);
    ProcessLocals motion{};
    uint32_t height_limit = 40;
    auto block = sparks.first;
    for (unsigned remaining = chips; remaining; --remaining, block += 192) {
        // The original has the burst return, then the saved count and the saved child below it.
        if ((remaining & 3u) == 0) {
            hit(next_group);
            motion.a8 = draw_zero_to(c, height_limit, 64) << 16;
            height_limit += 20;
        }
        motion.a9 = 0u - draw_zero_to(c, 0x58000, 96);
        motion.a10 = 200u << 16;
        motion.a11 = draw_zero_to(c, 0x80000, 96) - 0x40000;
        const auto child = spawn_process(c, parent, 0, move_bits_addr, motion);
        if (!child) return false;
        wr_long(c, *child + kBlock, block);
        wr_long(c, block + kDestination, motion.a8 | 200u);

        const auto entry = sparks.table + (draw_zero_to(c, 13, 128) << 7);
        const auto image = rd_long(c, entry);
        const auto palette = reserve_ladder_palette(c, rd_long(c, entry + 64));
        write_chip_appearance(c, block, *child, entry, image, palette);
    }
    motion.a10 = 0;
    publish_process_locals(c, motion);
    return spawn_process(c, parent, 0, shaker, motion).has_value();
}

namespace {
// The display interrupt consumes six longwords per image from the opposite end of the queue.
constexpr int kPageOffset = GSP_B(2), kDmaStatus = GSP_B(11), kQueued = GSP_B(13);
uint32_t blocks, shake, dma_resume;

Probe submitted("dma_it_out"), started("dma_it_out: DMA started (trap 1)"),
    queued("dma_it_out: already queued"), busy("dma_it_out: DMA busy"), drained("dma_it_out: negative count"),
    empty("BLAST_OUT_PROGRESS_TRANS: empty source"), hidden("BLAST_OUT_PROGRESS_TRANS: hidden block"),
    emitted("BLAST_OUT_PROGRESS_TRANS: a block out");

bool submit_dma(gsp_t *c)
{
    hit(submitted);
    c->r[A1] = c->r[kPageOffset];
    c->r[A10] = gsp_addxy(c, c->r[A10], c->r[A1]);
    for (int r : {A5, A8, A9, A10, A11, A12}) {
        c->r[A4] -= 32;
        wr_long(c, c->r[A4], c->r[r]);
    }
    c->r[kQueued] = gsp_add(c, c->r[kQueued], 1, 0);
    if (!(c->n ^ c->v) && !c->z) {
        hit(queued);
        return true;
    }

    c->st_rest &= ~GSP_ST_IE;
    c->fs[0] = 1;
    c->fe[0] = 0;
    c->r[A1] = 1;
    gsp_wr(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[B0] = rd_word(c, c->r[kDmaStatus]);
    // MOVE sets N/Z and clears V. The IRQ saves this status at entry.
    const bool dma_busy = static_cast<int32_t>(c->r[B0]) < 0;
    const auto status = dma_busy ? c->r[B0] : c->r[kQueued];
    GSP_NZ(c, status);
    c->v = 0;
    if (dma_busy) {
        hit(busy);
    } else if (static_cast<int32_t>(status) < 0) {
        hit(drained);
    } else {
        hit(started);
        if (!deliver_dma(c, dma_resume)) {
            gsp_trap(c, 1, dma_resume);
            if (!gsp_run_until(c, c->pc, dma_resume)) return false;
        }
    }
    c->st_rest |= GSP_ST_IE;
    return true;
}

bool blast_progress(gsp_t *c)
{
    c->r[A0] = 14 + 40; // Fixed ladder blocks followed by flying chips.
    c->r[A5] = 0x01000100u;
    c->r[A2] = blocks;
    do {
        // Control, source, destination, size, palette pointer, then the saved unmodified source.
        for (int r : {A12, A11, A10, A9, A8}) {
            c->r[r] = rd_long(c, c->r[A2]);
            c->r[A2] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], 32, 0);
        const auto visibility = c->r[A11] ? c->r[A12] : 0u;
        GSP_NZ(c, visibility);
        c->v = 0;
        if (!c->r[A11]) {
            hit(empty);
        } else if (static_cast<int32_t>(visibility) >= 0) {
            hit(hidden);
        } else {
            hit(emitted);
            c->r[A1] = rd_long(c, shake);
            c->r[A10] = gsp_add(c, c->r[A10], c->r[A1], 0);
            c->r[A8] = rd_word(c, c->r[A8] + 32);
            Frame dma_frame(c);
            if (!submit_dma(c)) return false;
        }
    } while (--c->r[A0]);
    return true;
}

// SCREEN.ASM line transition. Each table entry holds a 16.16 X position and visible width.
constexpr uint32_t kLineWidth = 400, kLineHeight = 43;
struct {
    uint32_t start, first, palette, image1, image2;
} line;

Probe line_frame("LINES: six bars"), bar_empty("DISPLAY_LINE: zero width"),
    bar_negative("DISPLAY_LINE: negative width"), bar_draw("DISPLAY_LINE: submitted"),
    bar_shift("DISPLAY_LINE: advance source"), bar_keep("DISPLAY_LINE: keep source");

bool draw_line(gsp_t *c)
{
    auto &r = c->r;
    const uint32_t image = (r[A2] & 1) ? line.image2 : line.image1;
    r[A11] = gsp_ld(c, image + eq::sys::ISAG, 1);
    const uint32_t x = gsp_ld(c, r[A3], 1) >> 16;
    r[A3] += c->fs[1];
    r[A10] = (r[A14] & ~0xffffu) | x;
    const int32_t width = static_cast<int32_t>(gsp_ld(c, r[A3], 1)) >> 16;
    r[A3] += c->fs[1];
    r[A0] = static_cast<uint32_t>(width);
    if (width <= 0) {
        hit(width == 0 ? bar_empty : bar_negative);
        return true;
    }

    hit(bar_draw);
    const uint32_t clipped = kLineWidth - r[A0];
    r[A1] = clipped;
    r[A12] = (r[A12] & ~0xffffu) | (clipped & 0xffffu);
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
    Frame dma_frame(c);
    return submit_dma(c);
}

bool lines(gsp_t *c)
{
    hit(line_frame);
    auto &r = c->r;
    r[A5] = 0x01000100u;
    r[A8] = rd_word(c, line.palette);
    r[A9] = (kLineHeight << 16) | kLineWidth;
    r[A12] = 0xd0020000u;
    r[A14] = 0;
    r[A3] = rd_long(c, line.start);
    r[A2] = 6;
    do {
        Frame display_frame(c);
        if (!draw_line(c)) return false;
        c->r[A14] = gsp_add(c, c->r[A14], kLineHeight << 16, 0);
    } while (--r[A2]);
    return true;
}

// LINES_VERT / DISPLAY_VERT_LINE: eight vertical bars 50 wide from the LINE_1 table ([x,y] position, height
// 16.16), the odd ones from VERTTRN2, the even ones' source moved on past the hidden rows.
struct {
    uint32_t image1, image2, top_left, bot_right, wake, prcslp, sucide;
} vline;
Probe vline_frame("LINES_VERT: eight bars"), vbar_empty("DISPLAY_VERT_LINE: no height"),
    vbar_draw("DISPLAY_VERT_LINE: submitted"), vbar_shift("DISPLAY_VERT_LINE: advance source"),
    vbar_keep("DISPLAY_VERT_LINE: odd bar"), vmove("MOVE_LINE_VERT"), vmove_top("MOVE_LINE_VERT: top left"),
    vmove_moves("MOVE_LINE_VERT: position moves"), vmove_closed("MOVE_LINE_VERT: closed"),
    vmove_opened("MOVE_LINE_VERT: opened");

bool draw_vertical_line(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = gsp_ld(c, vline.image1 + eq::sys::ISAG, 1);
    r[A0] = gsp_srl(c, r[A2], 1);
    if (c->c) r[A11] = gsp_ld(c, vline.image2 + eq::sys::ISAG, 1);
    r[A10] = gsp_srl(c, r[A14], 16);
    r[A0] = gsp_ld(c, r[A3], 1);
    r[A3] += c->fs[1];
    r[A10] = (r[A0] & 0xFFFF0000u) | (r[A10] & 0xFFFFu);
    r[A0] = gsp_ld(c, r[A3], 1);
    r[A3] += c->fs[1];
    r[A0] = gsp_sra(c, r[A0], 16);
    if (c->z || c->n) hit(vbar_empty);
    else {
        hit(vbar_draw);
        r[A1] = r[A0];
        r[A0] = gsp_sll(c, r[A0], 16);
        r[A9] = (r[A0] & 0xFFFF0000u) | (r[A9] & 0xFFFFu);
        r[A6] = gsp_srl(c, r[A2], 1);
        if (c->c) hit(vbar_keep);
        else {
            hit(vbar_shift);
            r[A6] = gsp_sub(c, 256, r[A1], 0);
            r[A1] = 50 * gsp_zext(r[A6], c->fs[1]);
            set_result_flags(c, r[A1]);
            r[A6] = r[A1];
            r[A1] = gsp_sll(c, r[A1], 2);
            r[A1] = gsp_add(c, r[A1], r[A6], 0);
            r[A11] = gsp_add(c, r[A11], r[A1], 0);
        }
        const Frame dma_frame(c);
        if (!submit_dma(c)) return false;
    }
    r[A14] = gsp_add(c, r[A14], 50u << 16, 0);
    return true;
}

bool vertical_lines(gsp_t *c)
{
    hit(vline_frame);
    auto &r = c->r;
    r[A5] = 0x01000100u;
    r[A8] = rd_word(c, line.palette);
    r[A9] = (256u << 16) | 50u;
    r[A12] = 0xd0020000u;
    r[A14] = 0;
    r[A3] = line.first;
    r[A2] = 8;
    do {
        const Frame display_frame(c);
        if (!draw_vertical_line(c)) return false;
    } while (--r[A2]);
    return true;
}

// MOVE_LINE_VERT (a process): bar a10 of LINE_1 grows by a11 (16.16; opening when negative) for a8 ticks, its
// position moving the other way on odd bars; then solid or gone, the clip edge moved.
int vertical_line_tick(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_srl(c, r[A10], 1);
    if (c->c) {
        hit(vmove_moves);
        r[A0] = gsp_sub(c, gsp_ld(c, r[A9], 1), r[A11], 0);
        gsp_st(c, r[A9], 1, r[A0]);
    }
    r[A0] = gsp_add(c, gsp_ld(c, r[A9] + 0x20, 1), r[A11], 0);
    gsp_st(c, r[A9] + 0x20, 1, r[A0]);
    return sleep(c, vline.prcslp, 1, vline.wake);
}

int vertical_line_wake(gsp_t *c)
{
    auto &r = c->r;
    if (--r[A8]) return vertical_line_tick(c);
    set_result_flags(c, r[A11]);
    if (!c->n) {
        hit(vmove_closed);
        r[A0] = 0x100u << 16;
        gsp_st(c, r[A9] + 0x20, 1, r[A0]);
        r[A0] = 0;
        gsp_st(c, r[A9], 1, 0);
        r[A1] = gsp_sub(c, 9, r[A10], 0);
        r[A3] = 50;
        r[A1] = r[A1] * 50;
        r[A1] = gsp_sub(c, 0, r[A1], 0);
        wr_word(c, vline.bot_right, r[A1]);
    } else {
        hit(vmove_opened);
        r[A0] = 0;
        gsp_st(c, r[A9] + 0x20, 1, 0);
        r[A0] = 0x100u << 16;
        gsp_st(c, r[A9], 1, r[A0]);
    }
    return die(c, vline.sucide);
}

int move_vertical_line(gsp_t *c)
{
    auto &r = c->r;
    hit(vmove);
    set_result_flags(c, r[A11]);
    if (c->n) {
        hit(vmove_top);
        r[A3] = 50;
        r[A1] = r[A10] * 50;
        set_result_flags(c, r[A1]);
        wr_word(c, vline.top_left, r[A1]);
    }
    r[A9] = gsp_add(c, gsp_sll(c, r[A10], 6), line.first, 0);
    return vertical_line_tick(c);
}

// MOVE_LINE keeps the remaining ticks, table cursor, bar index and signed 16.16 step in A8..A11.
uint32_t line_wake, which_way, top_left, bot_right, prcslp;
Probe moving_bar("MOVE_LINE: a bar"), moving_edge("MOVE_LINE: start edge"), solid_bar("MOVE_LINE: the bar solid"),
    cleared_bar("MOVE_LINE: cleared width"), expand_tick("EXPAND_LINE: a tick"), move_x("EXPAND_LINE: move X");

void set_line_edge(gsp_t *c, bool starting)
{
    const auto index = c->r[A10] - (starting ? 1u : 0u);
    const bool upward = static_cast<int32_t>(rd_word(c, which_way)) < 0;
    const auto edge = kLineHeight * (index + (upward ? 1u : 0u));
    if (starting == upward) wr_long(c, bot_right, (edge - 254u) << 16);
    else wr_long(c, top_left, edge << 16);
}

int expand_line(gsp_t *c)
{
    hit(expand_tick);
    const auto x = c->r[A9], width = x + 32;
    if (c->r[A10] & 1) {
        hit(move_x);
        wr_long(c, x, rd_long(c, x) - c->r[A11]);
    }
    wr_long(c, width, rd_long(c, width) + c->r[A11]);
    return sleep(c, prcslp, 1, line_wake);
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
    if (static_cast<int32_t>(r[A11]) < 0) {
        hit(cleared_bar);
        wr_long(c, r[A9] + 32, 0);
    } else {
        hit(solid_bar);
        wr_long(c, r[A9], 0);
        wr_long(c, r[A9] + 32, kLineWidth << 16);
        set_line_edge(c, false);
    }
    return die(c, sucide);
}

// PROGRESS.ASM screen effects. SHAKE_TABLE alternates a packed XY offset and a delay in ticks.
uint32_t shake_wake;
uint32_t shake_table, flash_process, refresh;
Probe shake_step("SHAKE_MY_WORLD: a step"), shake_done("SHAKE_MY_WORLD: end"),
    refresh_tick("DO_SET_IMAGE_AND_FLASH: tick"), create_flash("SET_IMAGE_AND_FLASH: create flash"),
    skip_flash("SET_IMAGE_AND_FLASH: skip flash");

int shake_next(gsp_t *c)
{
    const auto offset = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    wr_long(c, shake, offset);
    if (!offset) {
        hit(shake_done);
        return die(c, sucide);
    }
    hit(shake_step);
    const auto delay = rd_long(c, c->r[A8]);
    c->r[A8] += 32;
    return sleep(c, prcslp, delay, shake_wake);
}

int shake_world(gsp_t *c)
{
    c->r[A8] = shake_table;
    return shake_next(c);
}

}  // namespace

bool update_ladder_images(gsp_t *c)
{
    if (!call_cpp<layout_wrestler_sprites>(c)) return false;
    c->r[A0] = rd_word(c, eq::gsp::HCOUNT) & 3u;
    c->z = c->r[A0] == 0;
    if (!c->z) {
        hit(skip_flash);
        return true;
    }
    hit(create_flash);
    return create(c, 0, flash_process);
}

namespace {
int refresh_images(gsp_t *c)
{
    hit(refresh_tick);
    if (!call_cpp<update_main_background>(c)) return 1;
    {
        const Frame frame(c);
        if (!update_ladder_images(c)) return 1;
    }
    return sleep(c, LoopSleep{prclsp}, 1, refresh);
}

uint32_t switch_addr, skirt_palette, skirt_table, high_wake, low_wake;
Probe palette_tick("LOOK_FOR_PALS: a tick"), counted_press("LOOK_FOR_PALS: press"),
    released("LOOK_FOR_PALS: release"), selected("LOOK_FOR_PALS: selected");

bool switch_bit_set(gsp_t *c)
{
    return (native::in_word(c, native::kInSwitch, rd_long(c, switch_addr)) & 0x20u) != 0;
}

int wait_for_button(gsp_t *c, bool high)
{
    return sleep(c, prcslp, 1, high ? high_wake : low_wake);
}

int look_for_pals(gsp_t *c)
{
    c->r[A10] = 0;
    wr_word(c, skirt_palette, 0);
    c->r[A8] = 30;
    return wait_for_button(c, switch_bit_set(c));
}

template <bool WasHigh>
int palette_wake(gsp_t *c)
{
    hit(palette_tick);
    --c->r[A8];
    const bool high = switch_bit_set(c);
    // A transition gets another sample even when the 30-tick window just ended.
    if (high != WasHigh) {
        if (WasHigh) {
            hit(counted_press);
            ++c->r[A10];
        } else {
            hit(released);
        }
    } else if (static_cast<int32_t>(c->r[A8]) <= 0) {
        hit(selected);
        const auto slot = c->r[A10] & 7u;
        wr_word(c, skirt_palette, rd_word(c, skirt_table + 16 * slot));
        return die(c, sucide);
    }
    return wait_for_button(c, high);
}

template<DisplayOverlay Draw>
int overlay_entry(gsp_t *c) { return Draw(c) ? returns(c) : 1; }

struct Overlay {
    const char *name;
    DisplayOverlay draw;
    gsp_native_fn entry;
    mutable uint32_t address;
};
const Overlay overlays[] = {
    {"BLAST_OUT_PROGRESS_TRANS", blast_progress, overlay_entry<blast_progress>, 0},
    {"LINES", lines, overlay_entry<lines>, 0},
    {"LINES_VERT", vertical_lines, overlay_entry<vertical_lines>, 0}
};
} // namespace

DisplayOverlay find_display_overlay(uint32_t address)
{
    for (const auto &overlay : overlays) {
        if (address == overlay.address && address) {
            auto *entry = gsp_native_find_entry(address);
            if (entry && entry->fn == overlay.entry) return overlay.draw;
        }
    }
    return nullptr;
}

bool register_ladder(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    if (!bind_display_dma(s)) return false;
    bind_background_scene(s);
    bind_wrestler_sprites(s);
    bind_process_lists(s);
    move_bits_addr = s("MOVE_BITS");
    prclsp = s("PRCLSP");
    sucide = s("SUCIDE");
    blocks = s("PROG_BLOC_START");
    sparks = {blocks + 14 * 192, s("RANDOM_SPARK_TAB")};
    shake = s("SCREEN_SHAKE");
    dma_resume = s("#dmaok");
    which_way = s("WHICH_WAY");
    top_left = s("TOP_LEFT");
    bot_right = s("BOT_RIGHT");
    prcslp = s("PRCSLP");
    high_wake = s("PROGRESS::CHECK_BUT_DOWN.wake");
    low_wake = s("PROGRESS::CHECK_BUT_UP.wake");
    switch_addr = s("_switch_addr");
    skirt_palette = s("WHICH_SKIRT_PAL");
    skirt_table = s("WHICH_SKIRT_PALLETE");
    line_wake = s("SCREEN::NO_MOVE_LINE_X.wake");
    shake_wake = s("PROGRESS::SHAKE_IT_BABY.wake");
    shake_table = s("SHAKE_TABLE");
    flash_process = s("RANDOM_FLASHES");
    refresh = s("PROGRESS::DO_SET_IMAGE_AND_FLASH.wake");
    line = {s("LINE_START"), s("LINE_1"), s("which_pal"), s("HORZTRN1"), s("HORZTRN2")};
    vline = {s("VERTTRN1"), s("VERTTRN2"), s("TOP_LEFT"), s("BOT_RIGHT"), s("SCREEN::YOU_STAY_HERE.wake"), s("PRCSLP"), s("SUCIDE")};
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"CREATE_BITS", [](gsp_t *c) { return create_ladder_chips(c) ? returns(c) : 1; }}, {"MOVE_BITS", move_bits},
        {"dma_it_out", [](gsp_t *c) { return submit_dma(c) ? returns(c) : 1; }}, {"DUMRETS", returns},
        {"DISPLAY_VERT_LINE", [](gsp_t *c) { return draw_vertical_line(c) ? returns(c) : 1; }},
        {"MOVE_LINE_VERT", move_vertical_line},
        {"SCREEN::YOU_STAY_HERE.wake", vertical_line_wake},
        {"MOVE_LINE", move_line},
        {"SHAKE_MY_WORLD", shake_world},
        {"SET_IMAGE_AND_FLASH", [](gsp_t *c) { return update_ladder_images(c) ? returns(c) : 1; }}, {"DO_SET_IMAGE_AND_FLASH", refresh_images},
        {"LOOK_FOR_PALS", look_for_pals}
    };
    if (!error.empty()) return false;
    for (auto &overlay : overlays) {
        overlay.address = s(overlay.name);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(overlay.address, overlay.entry, overlay.name)) {
            error = std::string("cannot register ") + overlay.name;
            return false;
        }
    }
    for (const auto &[name, fn] : entries) {
        const uint32_t address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    struct Resume { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Resume resumes[] = {
        {line_wake, wake_line, "EXPAND_LINE: wake"}, {shake_wake, shake_next, "SHAKE_MY_WORLD: wake"},
        {high_wake, palette_wake<true>, "CHECK_BUT_DOWN: wake"}, {low_wake, palette_wake<false>, "CHECK_BUT_UP: wake"}
    };
    for (const auto &[addr, fn, name] : resumes) {
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game
