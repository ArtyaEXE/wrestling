// PAL.ASM: publish palette changes and apply the pending prefix during vblank.
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
uint32_t transfers;
native::Probe queued("pal_set: transfer queued"), copied("pal_transfer: a palette copied");

void publish_transfer(gsp_t *c, uint32_t source_slot, uint32_t source, uint32_t destination, uint32_t count,
                      unsigned address_bits, unsigned word_bits)
{
    native::hit(queued);
    gsp_wr(c, source_slot, address_bits, source);
    const auto destination_slot = source_slot + address_bits;
    gsp_wr(c, destination_slot, word_bits, destination);
    // Vblank can consume the entry as soon as its count appears.
    gsp_wr(c, destination_slot - P::PALDEST, word_bits, count);
}

}

void write_palette_colors(gsp_t *c, uint32_t dst, uint32_t value, unsigned width)
{
    auto *screen = native::screen();
    if (screen && dst >= P::COLRAM && dst - P::COLRAM <= 16u * video::kColors - width &&
        !(dst & 15) && (width == 16 || width == 32)) {
        const auto index = (dst - P::COLRAM) >> 4;
        screen->set_color(index, static_cast<uint16_t>(value));
        if (width == 32) screen->set_color(index + 1, static_cast<uint16_t>(value >> 16));
    } else {
        gsp_wr(c, dst, width, value);
    }
}

void observe_palette_copy() { native::hit(copied); }

void bind_palette_queue(const Symbols &s)
{
    transfers = s("PALTRAM");
}

bool queue_palette_transfer(gsp_t *c, uint32_t source, uint32_t destination, uint32_t count)
{
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        if (gsp_rd(c, slot, 16)) continue;
        publish_transfer(c, slot + P::PALSRC, source, destination, count, 32, 16);
        return true;
    }
    return false;
}

void queue_palette(gsp_t *c)
{
    auto &r = c->r;
    r[B0 + 1] = r[A3];
    r[A3] = transfers;
    for (r[B0] = P::NUMPALT; r[B0]; --r[B0]) {
        r[A14] = gsp_ld(c, r[A3], 0);
        r[A3] += c->fs[0];
        if (!r[A14]) {
            publish_transfer(c, r[A3], r[A0], r[A1], r[A2], c->fs[1], c->fs[0]);
            r[A3] += c->fs[1];
            break;
        }
        r[A3] = gsp_add(c, r[A3], P::PALTSIZ - P::PALSRC, 0);
    }
    r[A3] = r[B0 + 1];
    GSP_NZ(c, r[B0]);
    c->v = 0;
}

void transfer_pending_palettes(gsp_t *c)
{
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = transfers + i * P::PALTSIZ;
        const auto count = gsp_rd(c, slot, 16);
        if (!count) break;
        observe_palette_copy();
        wr_word(c, slot, 0);
        auto source = rd_long(c, slot + P::PALSRC);
        auto destination = P::COLRAM + 16 * gsp_rd(c, slot + P::PALDEST, 16);

        // Nine count bits describe a leading word, then pairs of colors.
        if (count & 1) {
            write_palette_colors(c, destination, gsp_rd(c, source, 16), 16);
            source += 16;
            destination += 16;
        }
        for (auto pairs = (count & 511) >> 1; pairs; --pairs) {
            write_palette_colors(c, destination, rd_long(c, source), 32);
            source += 32;
            destination += 32;
        }
    }
}

bool register_palette_queue(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    const auto queue = s("pal_set");
    if (!error.empty()) return false;
    if (!gsp_native_register(queue, 1, [](gsp_t *c) { queue_palette(c); return returns(c); }, "pal_set")) {
        error = "cannot register the palette transfer queue";
        return false;
    }
    return register_board_palette_transfer(s, error);
}
}
