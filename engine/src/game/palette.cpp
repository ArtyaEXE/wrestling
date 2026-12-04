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

void copy_colors(gsp_t *c, int field)
{
    const auto width = c->fs[field];
    const auto value = gsp_ld(c, c->r[A1], field);
    c->r[A1] += width;
    const auto dst = c->r[A2];
    auto *screen = native::screen();
    if (screen && dst >= P::COLRAM && dst - P::COLRAM <= 16u * video::kColors - width &&
        !(dst & 15) && (width == 16 || width == 32)) {
        const auto index = (dst - P::COLRAM) >> 4;
        screen->set_color(index, static_cast<uint16_t>(value));
        if (width == 32) screen->set_color(index + 1, static_cast<uint16_t>(value >> 16));
    } else {
        gsp_st(c, dst, field, value);
    }
    c->r[A2] += width;
}
}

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

void transfer_palettes(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = transfers;
    r[A6] = 0;
    r[A7] = P::COLRAM;
    for (r[A3] = P::NUMPALT; r[A3]; --r[A3]) {
        r[A4] = gsp_ld(c, r[A0], 0);
        GSP_NZ(c, r[A4]);
        c->v = 0;
        if (!r[A4]) break;
        native::hit(copied);
        gsp_st(c, r[A0], 0, r[A6]);
        r[A0] += c->fs[0];
        r[A1] = gsp_ld(c, r[A0], 1);
        r[A0] += c->fs[1];
        r[A2] = gsp_zext(gsp_ld(c, r[A0], 0), c->fs[0]);
        r[A0] += c->fs[0];
        r[A2] = gsp_add(c, r[A7], r[A2] << 4, 0);

        // Nine count bits describe a leading word, then pairs of colors.
        r[A4] = gsp_srl(c, r[A4] << 23, 24);
        if (c->c) copy_colors(c, 0);
        r[A4] = gsp_srl(c, r[A4], 1);
        if (c->c) copy_colors(c, 1);
        r[A4] = gsp_srl(c, r[A4], 1);
        if (c->c) {
            copy_colors(c, 1);
            copy_colors(c, 1);
        }
        for (; r[A4]; --r[A4])
            for (unsigned i = 0; i < 4; ++i) copy_colors(c, 1);
    }
}

bool register_palette_queue(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    const auto queue = s("pal_set"), transfer = s("pal_transfer");
    if (!error.empty()) return false;
    if (!gsp_native_register(queue, 1, [](gsp_t *c) { queue_palette(c); return returns(c); }, "pal_set") ||
        !gsp_native_register(transfer, 1, [](gsp_t *c) { transfer_palettes(c); return returns(c); }, "pal_transfer")) {
        error = "cannot register the palette transfer queue";
        return false;
    }
    return true;
}
}
