// PAL.ASM allocation table and PROGRESS.ASM ladder palette reservations.
#include "machine/reference_palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
using namespace palette_storage;

bool ladder_uses_palette(gsp_t *c, uint32_t source)
{
    namespace L = eq::progress_asm;
    // The three scratch registers used by IGNORE_THIS_PAL are restored on both returns.
    for (unsigned i = 0; i < L::NUM_PAL_BLOC; ++i) {
        const auto slot = lists.ladder + i * L::P_SIZE;
        const auto palette = gsp_ld(c, slot + L::P_WHICH_PAL, 1);
        if (palette && !gsp_sub(c, palette, source, 0)) {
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
    const auto link = [c](uint32_t address) { return gsp_ld(c, address, 1); };
    for (auto object = link(list); object; object = link(object)) {
        const auto palette = rd_word(c, object + eq::display::OPAL);
        c->r[A14] = palette;
        if (palette == color_map) return true;
    }
    return false;
}

void reclaim_palettes(gsp_t *c)
{
    native::hit(clean);
    for (unsigned i = 1; i < P::NUMPAL; ++i) {
        const auto slot = lists.palettes + i * P::PALRSIZ;
        const auto color_map = i * 0x101;
        if (!list_uses_palette(c, lists.foreground, color_map) &&
            !list_uses_palette(c, lists.background, color_map)) {
            const auto keep_ladder = rd_word(c, lists.keep_ladder);
            c->r[A14] = keep_ladder;
            bool keep = false;
            if (keep_ladder) {
                const auto source = gsp_ld(c, slot, 1);
                c->r[A0] = source;
                keep = ladder_uses_palette(c, source);
                if (keep) native::hit(protected_slot);
            }
            if (!keep) {
                native::hit(freed);
                gsp_st(c, slot, 1, 0);
            }
        }
        gsp_add(c, slot, P::PALRSIZ, 0);
    }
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

void clean_palettes(gsp_t *c)
{
    const auto requested = c->r[A0];
    reclaim_palettes(c);
    c->r[A0] = requested;
}

void clean_game_palettes(gsp_t *c) { Frame frame(c); clean_palettes(c); }

bool register_palette_lists(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_lists(s);
    const auto clean_entry = s("pal_clean"), find_entry = s("pal_find"), keep_entry = s("IGNORE_THIS_PAL");
    if (!error.empty()) return false;
    if (!register_native(clean_entry, 1, [](gsp_t *c) { clean_palettes(c); return returns(c); }, "pal_clean") ||
        !register_native(find_entry, 1, [](gsp_t *c) { find_palette(c); return returns(c); }, "pal_find") ||
        !register_native(keep_entry, 1, [](gsp_t *c) {
            ladder_uses_palette(c, c->r[A0]);
            return returns(c);
        }, "IGNORE_THIS_PAL")) {
        error = "cannot register palette lookup and cleaning";
        return false;
    }
    return true;
}
}
