// PAL.ASM: publish palette changes and apply the pending prefix during vblank.
#include "game/palette_data.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace palette_storage {
uint32_t transfers;
native::Probe queued("pal_set: transfer queued"), copied("pal_transfer: a palette copied");

void publish_transfer(gsp_t *c, uint32_t source_slot, PaletteTransfer transfer, unsigned address_bits, unsigned word_bits)
{
    native::hit(queued);
    write_raw(c, source_slot, address_bits, transfer.source);
    const auto destination_slot = source_slot + address_bits;
    write_raw(c, destination_slot, word_bits, transfer.destination);
    // Vblank can consume the entry as soon as its count appears.
    write_raw(c, destination_slot - eq::sys::PALDEST, word_bits, transfer.colors);
}

void write_colors(gsp_t *c, uint32_t dst, uint32_t value, unsigned width)
{
    auto &board = *machine::machine_of(c);
    if (board.direct_video && (width == 16 || width == 32) && dst >= eq::sys::COLRAM &&
        dst - eq::sys::COLRAM <= 16u * video::kColors - width && !(dst & 15)) {
        const auto index = (dst - eq::sys::COLRAM) >> 4;
        board.screen.set_color(index, static_cast<uint16_t>(value));
        if (width == 32) board.screen.set_color(index + 1, static_cast<uint16_t>(value >> 16));
    } else {
        write_raw(c, dst, width, value);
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
    if (c->palette_ram_base) {
        auto &pending = machine::machine_of(c)->palettes.pending;
        for (unsigned i = 0; i < pending.size(); ++i) {
            auto &entry = pending[i];
            count = entry.count.get();
            if (count) continue;
            native::hit(queued);
            entry.source.set(transfer.source);
            entry.destination.set(static_cast<uint16_t>(transfer.destination));
            entry.count.set(static_cast<uint16_t>(transfer.colors));
            return {P::NUMPALT - i, 0};
        }
        return {0, count};
    }
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        count = static_cast<uint16_t>(read_raw(c, slot, 16));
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
    auto &entries = machine::machine_of(c)->palettes.pending;
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        auto *entry = c->palette_ram_base ? &entries[i] : nullptr;
        const auto count = entry ? entry->count.get() : read_raw(c, slot, 16);
        if (!count) break;
        observe_copy();
        if (entry) entry->count.set(0);
        else wr_word(c, slot, 0);
        auto source = entry ? entry->source.get() : rd_long(c, slot + P::PALSRC);
        auto destination = P::COLRAM + 16 * (entry ? entry->destination.get() : read_raw(c, slot + P::PALDEST, 16));

        // Nine count bits describe a leading word, then pairs of colors.
        if (count & 1) {
            write_colors(c, destination, read_raw(c, source, 16), 16);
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

uint32_t palette_source(gsp_t *c, unsigned bank, uint32_t address)
{
    return c->palette_ram_base ? machine::machine_of(c)->palettes.loaded[bank].get() : rd_long(c, address);
}

void set_palette_source(gsp_t *c, unsigned bank, uint32_t address, uint32_t source)
{
    if (c->palette_ram_base) machine::machine_of(c)->palettes.loaded[bank].set(source);
    else wr_long(c, address, source);
}
}
