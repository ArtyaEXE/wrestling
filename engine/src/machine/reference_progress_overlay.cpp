// Exact register and DMA effects for the original SCREEN.ASM and PROGRESS.ASM entries.
#include "game/display.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
// The display interrupt consumes six longwords per image from the opposite end of the queue.
constexpr int kPageOffset = GSP_B(2), kDmaStatus = GSP_B(11), kQueued = GSP_B(13);

uint32_t blocks, shake, dma_resume;
using native::Probe;
using native::hit;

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
    uint32_t image1, image2;
} vline;
Probe vline_frame("LINES_VERT: eight bars"), vbar_empty("DISPLAY_VERT_LINE: no height"),
    vbar_draw("DISPLAY_VERT_LINE: submitted"), vbar_shift("DISPLAY_VERT_LINE: advance source"),
    vbar_keep("DISPLAY_VERT_LINE: odd bar");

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

template<bool (*Draw)(gsp_t *)> int overlay_entry(gsp_t *c) { return Draw(c) ? returns(c) : 1; }
template<bool (*Draw)(gsp_t *)> bool draw_overlay(gsp_t *c, DisplayPage) { return Draw(c); }

struct Overlay {
    const char *name;
    DisplayOverlay draw;
    gsp_native_fn entry;
    mutable uint32_t address;
};
const Overlay overlays[] = {
    {"BLAST_OUT_PROGRESS_TRANS", draw_overlay<blast_progress>, overlay_entry<blast_progress>, 0},
    {"LINES", draw_overlay<lines>, overlay_entry<lines>, 0},
    {"LINES_VERT", draw_overlay<vertical_lines>, overlay_entry<vertical_lines>, 0}
};
} // namespace

DisplayOverlay find_display_overlay(uint32_t address)
{
    for (const auto &overlay : overlays) {
        if (address == overlay.address && address) {
            auto *entry = find_native_entry(address);
            if (entry && entry->fn == overlay.entry) return overlay.draw;
        }
    }
    return nullptr;
}

bool register_progress_overlays(const Symbols &s)
{
    blocks = s("PROG_BLOC_START");
    shake = s("SCREEN_SHAKE");
    dma_resume = s("#dmaok");
    line = {s("LINE_START"), s("LINE_1"), s("which_pal"), s("HORZTRN1"), s("HORZTRN2")};
    vline = {s("VERTTRN1"), s("VERTTRN2")};
    const auto submit = s("dma_it_out"), vertical = s("DISPLAY_VERT_LINE");
    if (!s.error.empty()) return false;
    if (!register_native_entry(submit, [](gsp_t *c) { return submit_dma(c) ? returns(c) : 1; }, "dma_it_out") ||
        !register_native_entry(vertical, [](gsp_t *c) { return draw_vertical_line(c) ? returns(c) : 1; },
                                   "DISPLAY_VERT_LINE")) {
        s.error = "cannot register transition DMA helpers";
        return false;
    }
    for (auto &overlay : overlays) {
        overlay.address = s(overlay.name);
        if (!s.error.empty()) return false;
        if (!register_native_entry(overlay.address, overlay.entry, overlay.name)) {
            s.error = std::string("cannot register ") + overlay.name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
