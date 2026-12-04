#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
uint32_t transfers;

void copy_colors(gsp_t *c, int field)
{
    const auto width = c->fs[field];
    const auto value = gsp_ld(c, c->r[A1], field);
    c->r[A1] += width;
    write_palette_colors(c, c->r[A2], value, width);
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
        observe_palette_copy();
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

bool register_board_palette_transfer(const Symbols &s, std::string &error)
{
    transfers = s("PALTRAM");
    const auto entry = s("pal_transfer");
    if (!error.empty()) return false;
    if (gsp_native_register(entry, 1, [](gsp_t *c) { transfer_palettes(c); return returns(c); }, "pal_transfer"))
        return true;
    error = "cannot register board palette transfer";
    return false;
}
} // namespace wwf::game
