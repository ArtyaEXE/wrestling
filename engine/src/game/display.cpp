// DISPLAY.ASM: the DMA interrupt consumes one display command and returns to the interrupted code.
#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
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
uint32_t dma_irq;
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

bool register_dma_interrupt(const SymbolLookup &sym, std::string &error)
{
    dma_irq = Symbols{sym, error}("dma_irq");
    if (!error.empty()) return false;
    if (!gsp_native_register(dma_irq, 1, consume_entry, "dma_irq")) {
        error = "cannot register dma_irq";
        return false;
    }
    return true;
}
} // namespace wwf::game
