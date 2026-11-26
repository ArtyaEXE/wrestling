// DISPLAY.ASM: the DMA interrupt consumes one display command and returns to the interrupted code.
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>

namespace wwf::game {
namespace {
struct DmaEntry {
    // offset/control, source, x/y, width/height, palette/color, scale x/y
    std::array<uint16_t, 12> words{};
    static constexpr unsigned pairs = 6, bits = pairs * 32;
};
DmaDrawFn draw_entry;
void *draw_user;
uint32_t dma_irq, object_trap_return, background_trap_return;
native::Probe p_ol("dma_objlst2d: an object"), p_ol_nodisp("dma_objlst2d: not displayed"),
    p_ol_world("dma_objlst2d: world relative"), p_ol_bobj("dma_objlst2d: background object"),
    p_ol_flip("dma_objlst2d: flipped"), p_ol_clip("dma_objlst2d: clipped"), p_ol_out("dma_objlst2d: clipped away"),
    p_ol_zc("dma_objlst2d: clipped, zero compression (no skip)"), p_ol_narrow("dma_objlst2d: clipped to 8 wide or less"),
    p_ol_skip("dma_objlst2d: clipped: skip into the image"), p_ol_start("dma_objlst2d: blitter idle: trap 1"),
    p_ol_busy("dma_objlst2d: queued behind others");
native::Probe p_bg("dma_background: a block"), p_bg_vflip("dma_background: vertically flipped");


native::Probe next_entry("dma_irq: next queue entry to the blitter"), empty("dma_irq: queue empty: DMA interrupt off"),
    direct("dma_irq: the entry straight to the engine's blitter"), bus("dma_irq: register writes");

int consume_entry(gsp_t *c)
{
    // B12, B13 and B14 are the display queue's persistent destination, pending count minus one and read cursor.
    auto &destination = c->r[B0 + 12], &remaining = c->r[B0 + 13], &cursor = c->r[B0 + 14];
    if (draw_entry && c->fs[1] == 32 && destination == eq::sys::DMAREGS &&
        cursor >= machine::kRamBase + DmaEntry::bits && cursor <= machine::kRamEnd) {
        native::hit(direct);
        DmaEntry entry;
        cursor -= DmaEntry::bits;
        destination -= DmaEntry::bits;
        for (unsigned i = 0; i < entry.pairs; ++i) {
            const auto pair = rd_long(c, cursor + i * 32);
            entry.words[2 * i] = static_cast<uint16_t>(pair);
            entry.words[2 * i + 1] = static_cast<uint16_t>(pair >> 16);
        }
        draw_entry(draw_user, entry.words.data());
    } else {
        native::hit(bus);
        // In particular, overlapping addresses observe earlier writes. Control is written last.
        for (unsigned i = 0; i < DmaEntry::pairs; ++i) {
            cursor -= c->fs[1];
            const auto value = gsp_ld(c, cursor, 1);
            destination -= c->fs[1];
            gsp_st(c, destination, 1, value);
        }
    }
    destination += DmaEntry::bits;
    if (static_cast<int32_t>(--remaining) < 0) {
        native::hit(empty);
        gsp_wr(c, eq::gsp::INTENB + 1, 1, destination & 1u);
        remaining = UINT32_MAX;
    } else {
        native::hit(next_entry);
    }
    gsp_set_st(c, gsp_pop(c));
    c->pc = gsp_pop(c);
    return 1;
}
} // namespace

namespace {
namespace D = eq::display;
uint32_t xy(uint32_t x, uint32_t y) { return (x & 0xffffu) | (y << 16); }
int x_coord(uint32_t v) { return static_cast<int16_t>(v); }
int y_coord(uint32_t v) { return static_cast<int16_t>(v >> 16); }

// A8 through A12 hold the object's hardware fields across the trap and on return to DISPLAY.
bool prepare_sprite(gsp_t *c, uint32_t slot, bool background)
{
    auto &r = c->r;
    auto &size = r[A9], &position = r[A10], &source = r[A11], &control = r[A12];
    native::hit(background ? p_bg : p_ol);
    if (!background) {
        r[A1] = rd_word(c, slot + D::OFLAGS);
        if (r[A1] & D::M_NODISP) { native::hit(p_ol_nodisp); return false; }
        r[A5] = rd_long(c, slot + D::OSCALE);
    }
    const auto fields = slot + r[B0 + 5];
    r[A1] = rd_word(c, fields);
    const auto data = fields + c->fs[0];
    control = rd_long(c, data);
    source = rd_long(c, data + 32);
    size = rd_long(c, data + 64);
    r[A8] = rd_long(c, data + 96);
    position = xy(rd_word(c, slot + D::OXPOS), rd_long(c, slot + D::OYVAL) >> 16);
    if (!(r[A1] & D::M_SCRNREL)) {
        native::hit(p_ol_world);
        r[A6] = r[B0 + 4];
        position = gsp_subxy(c, position, r[A6]);
    }
    const bool flip_x = (control & D::M_FLIPH) != 0;
    const bool flip_y = background && (control & D::M_FLIPV);
    if (!background && !(r[A1] & D::M_BOBJ)) {
        auto offset = rd_long(c, slot + D::ODOFF);
        if (flip_x) {
            native::hit(p_ol_flip);
            offset = xy(size - 1 - offset, offset >> 16);
        }
        position = gsp_subxy(c, position, offset);
    } else if (!background) {
        native::hit(p_ol_bobj);
    }
    const auto bottom_right = gsp_subxy(c, gsp_addxy(c, position, size), r[A13]);
    const auto right = std::max(0, x_coord(bottom_right)), bottom = std::max(0, y_coord(bottom_right));
    r[B0] = xy(right, bottom);
    r[A7] = gsp_subxy(c, r[A14], position);
    const auto left = std::max(0, x_coord(r[A7])), top = std::max(0, y_coord(r[A7]));
    const bool compressed = (control & 128) != 0;
    if (!compressed) position = gsp_addxy(c, position, xy(left, top));
    r[A3] = xy(left, top);
    r[A2] = gsp_add(c, r[B0], r[A3], 0);
    if (r[A2]) {
        native::hit(p_ol_clip);
        r[A6] = size;
        size = gsp_subxy(c, size, r[A2]);
        if (x_coord(size) <= 0 || y_coord(size) <= 0) { native::hit(p_ol_out); return false; }
        if (compressed) {
            native::hit(p_ol_zc);
            size = r[A6];
        } else {
            if (static_cast<uint16_t>(r[A2])) {
                r[A1] = gsp_sub(c, static_cast<uint16_t>(size), 8, 0);
                if (static_cast<int32_t>(r[A1]) <= 0) { native::hit(p_ol_narrow); return false; }
            }
            native::hit(p_ol_skip);
            const auto width = static_cast<uint16_t>(r[A6]);
            size = xy(width, size >> 16);
            const auto skip_x = flip_x ? right : left;
            if (flip_x) position = gsp_subxy(c, position, static_cast<unsigned>(left + right));
            const auto skip_y = flip_y ? bottom : top;
            if (skip_y) r[A6] = width;
            const auto depth = (control >> 12) & 7u;
            r[A3] = (skip_y * static_cast<uint32_t>(width) + skip_x) * (depth ? depth : 8);
            source += r[A3];
            r[A2] <<= 16;
            control = gsp_addxy(c, control, r[A2]);
        }
    }
    if (flip_x) position = gsp_addxy(c, position, static_cast<uint16_t>(size - 1));
    if (flip_y) {
        native::hit(p_bg_vflip);
        position = gsp_addxy(c, position, xy(0, (size >> 16) - 1));
    }
    r[A1] = r[B0 + 2];
    position = gsp_addxy(c, position, r[A1]);
    control = (control >> 16) | (control << 16);
    return true;
}

bool enqueue_sprite(gsp_t *c, uint32_t trap_return)
{
    auto &r = c->r;
    for (int reg : {A5, A8, A9, A10, A11, A12}) {
        r[A4] -= 32;
        wr_long(c, r[A4], r[reg]);
    }
    auto &remaining = r[B0 + 13];
    remaining = gsp_add(c, remaining, 1, 0);
    if (!c->z && !(c->n ^ c->v)) { native::hit(p_ol_busy); return true; }
    c->st_rest &= ~GSP_ST_IE;
    r[A1] = 1;
    gsp_wr(c, eq::gsp::INTENB + 1, 1, 1);
    c->fs[0] = 16;
    c->fe[0] = 1;
    r[B0] = rd_word(c, r[B0 + 11]);
    const auto status = static_cast<int32_t>(r[B0]) < 0 ? r[B0] : remaining;
    GSP_NZ(c, status);
    c->v = 0;
    if (!c->n) {
        native::hit(p_ol_start);
        if (!start_dma_interrupt(c, trap_return)) return false;
    }
    c->st_rest |= GSP_ST_IE;
    return true;
}
} // namespace

bool queue_display_list(gsp_t *c, bool background)
{
    if (background) c->r[A5] = xy(256, 256);
    auto &link = c->r[A0];
    while ((link = rd_long(c, link)) != 0) {
        if (prepare_sprite(c, link, background) &&
            !enqueue_sprite(c, background ? background_trap_return : object_trap_return)) return false;
    }
    GSP_NZ(c, link);
    c->v = 0;
    return true;
}

void set_dma_draw(DmaDrawFn draw, void *user)
{
    draw_entry = draw;
    draw_user = user;
}

bool start_dma_interrupt(gsp_t *c, uint32_t return_pc)
{
    gsp_trap(c, 1, return_pc);
    if (c->pc != dma_irq) return false;
    consume_entry(c);
    return c->pc == return_pc;
}

bool register_display_dma(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    dma_irq = s("dma_irq");
    object_trap_return = s("__blk199#dmaok");
    background_trap_return = s("__blk205#dmaok");
    const auto objects = s("dma_objlst2d"), background = s("dma_background");
    if (!error.empty()) return false;
    if (!gsp_native_register(dma_irq, 1, consume_entry, "dma_irq") ||
        !gsp_native_register(objects, 1, [](gsp_t *c) { return queue_display_list(c, false) ? returns(c) : 1; }, "dma_objlst2d") ||
        !gsp_native_register(background, 1, [](gsp_t *c) { return queue_display_list(c, true) ? returns(c) : 1; }, "dma_background")) {
        error = "cannot register display DMA";
        return false;
    }
    return true;
}
} // namespace wwf::game
