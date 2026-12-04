// PAL.ASM: publish palette changes and apply the pending prefix during vblank.
#include "game/palette_data.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace palette_storage {
uint32_t transfers;
native::Probe queued("pal_set: transfer queued"), copied("pal_transfer: a palette copied");

void publish_transfer(gsp_t *c, uint32_t source_slot, PaletteTransfer transfer, unsigned address_bits, unsigned word_bits)
{
    native::hit(queued);
    gsp_wr(c, source_slot, address_bits, transfer.source);
    const auto destination_slot = source_slot + address_bits;
    gsp_wr(c, destination_slot, word_bits, transfer.destination);
    // Vblank can consume the entry as soon as its count appears.
    gsp_wr(c, destination_slot - eq::sys::PALDEST, word_bits, transfer.colors);
}

void write_colors(gsp_t *c, uint32_t dst, uint32_t value, unsigned width)
{
    auto *screen = native::screen();
    if (screen && dst >= eq::sys::COLRAM && dst - eq::sys::COLRAM <= 16u * video::kColors - width &&
        !(dst & 15) && (width == 16 || width == 32)) {
        const auto index = (dst - eq::sys::COLRAM) >> 4;
        screen->set_color(index, static_cast<uint16_t>(value));
        if (width == 32) screen->set_color(index + 1, static_cast<uint16_t>(value >> 16));
    } else {
        gsp_wr(c, dst, width, value);
    }
}

void observe_copy() { native::hit(copied); }
} // namespace palette_storage

namespace {
namespace P = eq::sys;
using namespace palette_storage;
}

void bind_palette_queue(const Symbols &s)
{
    transfers = s("PALTRAM");
}

PaletteAdmission offer_palette_transfer(gsp_t *c, PaletteTransfer transfer)
{
    uint16_t count = 0;
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        count = static_cast<uint16_t>(gsp_rd(c, slot, 16));
        if (count) continue;
        publish_transfer(c, slot + P::PALSRC, transfer, 32, 16);
        return {P::NUMPALT - i, 0};
    }
    return {0, count};
}

bool queue_palette_transfer(gsp_t *c, uint32_t source, uint32_t destination, uint32_t count)
{
    return offer_palette_transfer(c, {source, destination, count}).remaining != 0;
}

void transfer_pending_palettes(gsp_t *c)
{
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        const auto count = gsp_rd(c, slot, 16);
        if (!count) break;
        observe_copy();
        wr_word(c, slot, 0);
        auto source = rd_long(c, slot + P::PALSRC);
        auto destination = P::COLRAM + 16 * gsp_rd(c, slot + P::PALDEST, 16);

        // Nine count bits describe a leading word, then pairs of colors.
        if (count & 1) {
            write_colors(c, destination, gsp_rd(c, source, 16), 16);
            source += 16;
            destination += 16;
        }
        for (auto pairs = (count & 511) >> 1; pairs; --pairs) {
            write_colors(c, destination, rd_long(c, source), 32);
            source += 32;
            destination += 32;
        }
    }
}
}
