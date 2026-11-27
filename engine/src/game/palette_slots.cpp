// PAL.ASM allocation table and PROGRESS.ASM ladder palette reservations.
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
struct {
    uint32_t palettes, foreground, background, keep_ladder, ladder;
} lists;
native::Probe clean("pal_clean"), freed("pal_clean: a palette freed"), protected_slot("pal_clean: ladder reservation");

bool ladder_uses_palette(gsp_t *c)
{
    namespace L = eq::progress_asm;
    // The three scratch registers used by IGNORE_THIS_PAL are restored on both returns.
    for (unsigned i = 0; i < L::NUM_PAL_BLOC; ++i) {
        const auto slot = lists.ladder + i * L::P_SIZE;
        const auto palette = gsp_ld(c, slot + L::P_WHICH_PAL, 1);
        if (palette && !gsp_sub(c, palette, c->r[A0], 0)) {
            c->c = 1;
            return true;
        }
        gsp_add(c, slot, L::P_SIZE, 0);
    }
    c->c = 0;
    return false;
}

bool list_uses_palette(gsp_t *c, uint32_t list, uint32_t color_map)
{
    for (auto object = gsp_ld(c, list, 1); object; object = gsp_ld(c, object, 1)) {
        c->r[A14] = rd_word(c, object + eq::display::OPAL);
        if (c->r[A14] == color_map) return true;
    }
    return false;
}

}

void find_palette(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = lists.palettes;
    for (r[B0] = P::NUMPAL; r[B0]; --r[B0]) {
        r[A14] = gsp_ld(c, r[A1], 1);
        r[A1] += c->fs[1];
        if (!gsp_sub(c, r[A14], r[A0], 0)) {
            r[A14] = r[A1];
            r[B0] = P::NUMPAL - r[B0];
            r[A0] = r[B0] * 0x101;
            r[A1] = gsp_add(c, r[B0] << 8, 1, 0);
            return;
        }
    }
    r[A0] = 0;
    c->z = 1;
}

void bind_palette_lists(const Symbols &s)
{
    lists = {s("PALRAM"), s("OBJLST"), s("BAKLST"), s("IGNORE_SPECIAL"), s("PAL_BLOC_START")};
}

void clean_palettes(gsp_t *c)
{
    native::hit(clean);
    const auto requested = c->r[A0];
    for (unsigned i = 1; i < P::NUMPAL; ++i) {
        const auto slot = lists.palettes + i * P::PALRSIZ;
        const auto color_map = i * 0x101;
        if (!list_uses_palette(c, lists.foreground, color_map) && !list_uses_palette(c, lists.background, color_map)) {
            c->r[A14] = rd_word(c, lists.keep_ladder);
            bool keep = false;
            if (c->r[A14]) {
                c->r[A0] = gsp_ld(c, slot, 1);
                keep = ladder_uses_palette(c);
                if (keep) native::hit(protected_slot);
            }
            if (!keep) {
                native::hit(freed);
                gsp_st(c, slot, 1, 0);
            }
        }
        gsp_add(c, slot, P::PALRSIZ, 0);
    }
    c->r[A0] = requested;
}

bool register_palette_lists(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_lists(s);
    const auto clean_entry = s("pal_clean"), find_entry = s("pal_find"), keep_entry = s("IGNORE_THIS_PAL");
    if (!error.empty()) return false;
    if (!gsp_native_register(clean_entry, 1, [](gsp_t *c) { clean_palettes(c); return returns(c); }, "pal_clean") ||
        !gsp_native_register(find_entry, 1, [](gsp_t *c) { find_palette(c); return returns(c); }, "pal_find") ||
        !gsp_native_register(keep_entry, 1, [](gsp_t *c) { ladder_uses_palette(c); return returns(c); }, "IGNORE_THIS_PAL")) {
        error = "cannot register palette lookup and cleaning";
        return false;
    }
    return true;
}
}
