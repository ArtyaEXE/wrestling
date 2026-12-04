#include "game/display.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t blocks, shake, dma_return;
    uint32_t line_start, first_line, line_palette;
    uint32_t horizontal[2], vertical[2];
} data;

using native::Probe;
using native::hit;
Probe submitted("dma_it_out"), started("dma_it_out: DMA started (trap 1)"),
    queued("dma_it_out: already queued"), busy("dma_it_out: DMA busy"), drained("dma_it_out: negative count"),
    empty("BLAST_OUT_PROGRESS_TRANS: empty source"), hidden("BLAST_OUT_PROGRESS_TRANS: hidden block"),
    emitted("BLAST_OUT_PROGRESS_TRANS: a block out"),
    lines_frame("LINES: six bars"), bar_empty("DISPLAY_LINE: zero width"),
    bar_negative("DISPLAY_LINE: negative width"), bar_draw("DISPLAY_LINE: submitted"),
    bar_shift("DISPLAY_LINE: advance source"), bar_keep("DISPLAY_LINE: keep source"),
    vertical_frame("LINES_VERT: eight bars"), vbar_empty("DISPLAY_VERT_LINE: no height"),
    vbar_draw("DISPLAY_VERT_LINE: submitted"), vbar_shift("DISPLAY_VERT_LINE: advance source"),
    vbar_keep("DISPLAY_VERT_LINE: odd bar");

struct Blit {
    uint32_t control, source, destination, size, palette;
    uint32_t scale = 0x01000100u;
};

uint32_t xy(uint32_t x, uint32_t y)
{
    return (x & 0xffffu) | (y << 16);
}

DisplayPage legacy_page(const gsp_t *c)
{
    const auto page = c->r[B0 + 2];
    return {page & 0xffffu, page >> 16};
}

bool enqueue_blit(gsp_t *c, DisplayPage page, const Blit &blit)
{
    hit(submitted);
    // The queue cursor and interrupt state still cross the display boundary.
    auto &cursor = c->r[A4];
    const auto destination = gsp_addxy(c, blit.destination, xy(page.x, page.y));
    for (const auto pair : {blit.scale, blit.palette, blit.size, destination, blit.source, blit.control}) {
        cursor -= 32;
        wr_long(c, cursor, pair);
    }
    auto &count = c->r[B0 + 13];
    const auto previous = static_cast<int32_t>(count++);
    if (previous >= 0) {
        hit(queued);
        return true;
    }

    c->st_rest &= ~GSP_ST_IE;
    gsp_wr(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    auto &dma_word = c->r[B0];
    dma_word = rd_word(c, eq::sys::DMACTRL);
    const bool dma_busy = static_cast<int32_t>(dma_word) < 0;
    const auto status = dma_busy ? dma_word : count;
    set_result_flags(c, status);
    if (dma_busy) hit(busy);
    else if (static_cast<int32_t>(status) < 0) hit(drained);
    else {
        hit(started);
        if (!start_dma_interrupt(c, data.dma_return)) return false;
    }
    c->st_rest |= GSP_ST_IE;
    return true;
}

bool draw_debris(gsp_t *c, DisplayPage page)
{
    const auto shake = rd_long(c, data.shake);
    auto block = data.blocks;
    for (unsigned index = 0; index < 14 + 40; ++index, block += 192) {
        const auto source = rd_long(c, block + 32);
        if (!source) {
            hit(empty);
            continue;
        }
        const auto control = rd_long(c, block);
        if (static_cast<int32_t>(control) >= 0) {
            hit(hidden);
            continue;
        }
        hit(emitted);
        const auto destination = rd_long(c, block + 64) + shake;
        const auto size = rd_long(c, block + 96);
        const auto palette = rd_word(c, rd_long(c, block + 128) + 32);
        if (!enqueue_blit(c, page, {control, source, destination, size, palette})) return false;
    }
    return true;
}

bool draw_horizontal(gsp_t *c, DisplayPage page)
{
    hit(lines_frame);
    constexpr uint32_t width = 400, height = 43;
    const auto start = rd_long(c, data.line_start);
    const auto palette = rd_word(c, data.line_palette);
    const auto alternate = start != data.first_line;
    for (unsigned row = 0; row < 6; ++row) {
        const auto record = start + row * 64;
        const auto visible = static_cast<int32_t>(rd_long(c, record + 32)) >> 16;
        if (visible <= 0) {
            hit(visible ? bar_negative : bar_empty);
            continue;
        }
        hit(bar_draw);
        const auto clipped = width - static_cast<unsigned>(visible);
        const bool odd = (row & 1u) != 0;
        auto source = rd_long(c, data.horizontal[odd] + eq::sys::ISAG);
        if (odd == alternate) {
            hit(bar_shift);
            source += 5 * clipped;
        } else {
            hit(bar_keep);
        }
        const auto position = xy(rd_long(c, record) >> 16, row * height);
        if (!enqueue_blit(c, page, {0xd0020000u | (clipped & 0xffff), source, position,
                                   xy(width, height), palette})) return false;
    }
    return true;
}

bool draw_vertical_bar(gsp_t *c, DisplayPage page, uint32_t record, uint32_t x, bool odd, uint32_t palette)
{
    constexpr uint32_t width = 50, height = 256;
    const auto visible = static_cast<int32_t>(rd_long(c, record + 32)) >> 16;
    if (visible <= 0) {
        hit(vbar_empty);
        return true;
    }
    hit(vbar_draw);
    auto source = rd_long(c, data.vertical[odd] + eq::sys::ISAG);
    if (!odd) {
        hit(vbar_shift);
        source += width * 5 * (height - static_cast<unsigned>(visible));
    } else {
        hit(vbar_keep);
    }
    const auto position = xy(x, rd_long(c, record) >> 16);
    return enqueue_blit(c, page, {0xd0020000u, source, position, xy(width, visible), palette});
}

bool draw_vertical(gsp_t *c, DisplayPage page)
{
    hit(vertical_frame);
    const auto palette = rd_word(c, data.line_palette);
    for (unsigned col = 0; col < 8; ++col) {
        if (!draw_vertical_bar(c, page, data.first_line + col * 64, col * 50, col & 1, palette)) return false;
    }
    return true;
}

int enter_dma_helper(gsp_t *c)
{
    const auto page = legacy_page(c);
    const Blit command{c->r[A12], c->r[A11], c->r[A10], c->r[A9], c->r[A8], c->r[A5]};
    return enqueue_blit(c, page, command) ? returns(c) : 1;
}

int enter_vertical_bar(gsp_t *c)
{
    const auto record = c->r[A3], x = c->r[A14] >> 16;
    c->r[A3] += 64;
    c->r[A14] += 50u << 16;
    return draw_vertical_bar(c, legacy_page(c), record, x, c->r[A2] & 1, c->r[A8]) ? returns(c) : 1;
}

template<DisplayOverlay Draw> int overlay_entry(gsp_t *c) { return Draw(c, legacy_page(c)) ? returns(c) : 1; }

struct Overlay {
    const char *name;
    DisplayOverlay draw;
    gsp_native_fn entry;
    mutable uint32_t address;
};
const Overlay overlays[]{
    {"BLAST_OUT_PROGRESS_TRANS", draw_debris, overlay_entry<draw_debris>, 0},
    {"LINES", draw_horizontal, overlay_entry<draw_horizontal>, 0},
    {"LINES_VERT", draw_vertical, overlay_entry<draw_vertical>, 0}
};
} // namespace

DisplayOverlay find_display_overlay(uint32_t address)
{
    for (const auto &overlay : overlays) {
        if (address == overlay.address && address) {
            const auto *entry = gsp_native_find_entry(address);
            if (entry && entry->fn == overlay.entry) return overlay.draw;
        }
    }
    return nullptr;
}

bool register_progress_overlays(const Symbols &s)
{
    data = {s("PROG_BLOC_START"), s("SCREEN_SHAKE"), s("#dmaok"), s("LINE_START"), s("LINE_1"), s("which_pal"),
            {s("HORZTRN1"), s("HORZTRN2")}, {s("VERTTRN1"), s("VERTTRN2")}};
    const auto helper = s("dma_it_out"), vertical = s("DISPLAY_VERT_LINE");
    if (!s.error.empty()) return false;
    if (!gsp_native_register_entry(helper, enter_dma_helper, "dma_it_out") ||
        !gsp_native_register_entry(vertical, enter_vertical_bar, "DISPLAY_VERT_LINE")) {
        s.error = "cannot register transition DMA helpers";
        return false;
    }
    for (auto &overlay : overlays) {
        overlay.address = s(overlay.name);
        if (!s.error.empty()) return false;
        if (!gsp_native_register_entry(overlay.address, overlay.entry, overlay.name)) {
            s.error = std::string("cannot register ") + overlay.name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
