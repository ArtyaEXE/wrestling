#include "machine/reference_palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
using namespace palette_storage;

void copy_colors(gsp_t *c, int field)
{
    const auto width = c->fs[field];
    const auto value = gsp_ld(c, c->r[A1], field);
    c->r[A1] += width;
    write_colors(c, c->r[A2], value, width);
    c->r[A2] += width;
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
        observe_copy();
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

} // namespace

void queue_palette(gsp_t *c)
{
    auto &r = c->r;
    r[B0 + 1] = r[A3];
    r[A3] = transfers;
    for (r[B0] = P::NUMPALT; r[B0]; --r[B0]) {
        r[A14] = gsp_ld(c, r[A3], 0);
        r[A3] += c->fs[0];
        if (!r[A14]) {
            publish_transfer(c, r[A3], {r[A0], r[A1], r[A2]}, c->fs[1], c->fs[0]);
            r[A3] += c->fs[1];
            break;
        }
        r[A3] = gsp_add(c, r[A3], P::PALTSIZ - P::PALSRC, 0);
    }
    r[A3] = r[B0 + 1];
    GSP_NZ(c, r[B0]);
    c->v = 0;
}

bool register_palette_queue(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    const auto enqueue = s("pal_set"), entry = s("pal_transfer");
    if (!error.empty()) return false;
    if (register_native(enqueue, 1, [](gsp_t *c) { queue_palette(c); return returns(c); }, "pal_set") &&
        register_native(entry, 1, [](gsp_t *c) { transfer_palettes(c); return returns(c); }, "pal_transfer"))
        return true;
    error = "cannot register board palette transfer";
    return false;
}
} // namespace wwf::game
