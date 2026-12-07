// PAL.ASM foreground allocation, reclamation and the boot palette.
#include "machine/reference_palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
using namespace palette_storage;

bool find_slot(gsp_t *c, bool match_source)
{
    auto &r = c->r;
    r[A1] = match_source ? pool.loaded : pool.foreground;
    for (r[A3] = match_source ? P::NUMPAL : P::NMFPAL; r[A3]; --r[A3]) {
        r[A2] = gsp_ld(c, r[A1], 1);
        r[A1] += c->fs[1];
        if (match_source) {
            if (!gsp_sub(c, r[A2], r[A0], 0)) return true;
        } else {
            GSP_NZ(c, r[A2]);
            c->v = 0;
            if (!r[A2]) return true;
        }
    }
    return false;
}

bool load_slot(gsp_t *c)
{
    auto &r = c->r;
    native::hit(missing);
    if (!find_slot(c, false)) {
        native::hit(reclaimed);
        { Frame frame(c); clean_palettes(c); }
        if (!find_slot(c, false)) return false;
    }
    gsp_push(c, r[A0]);
    gsp_push(c, r[A1]);
    r[A1] = gsp_sll(c, P::NUMPAL - r[A3], 8);
    r[A2] = rd_word(c, r[A0]);
    r[A0] += c->fs[0];
    { Frame frame(c); queue_palette(c); }
    r[A1] = gsp_pop(c);
    r[A0] = gsp_pop(c);
    if (c->z) return false;
    native::hit(allocated);
    r[A1] -= c->fs[1];
    gsp_st(c, r[A1], 1, r[A0]);
    return true;
}
}

bool get_foreground_palette_answer(gsp_t *c, bool &answer)
{
    const bool ok = get_foreground_palette(c);
    answer = c->c != 0;  // reference build: boundary, the machine's carry
    return ok;
}

bool get_foreground_palette(gsp_t *c)
{
    auto &r = c->r;
    gsp_push(c, r[A2]);
    gsp_push(c, r[A3]);
    bool ok = find_slot(c, true);
    if (ok) native::hit(reused);
    else ok = load_slot(c);
    const auto index = P::NUMPAL - r[A3];
    r[A3] = gsp_pop(c);
    r[A2] = gsp_pop(c);
    if (ok) {
        r[A0] = index * 0x101;
        r[A1] = gsp_add(c, r[A1], 1, 0);
    } else {
        native::hit(unavailable);
        r[A0] = 0;
        GSP_NZ(c, r[A2]); // PULL A2 is the last flag-setting move before CLR A0.
        c->v = 0;
        c->z = 1;
    }
    // Allocation failure is returned to game code in Z.
    return true;
}

bool init_palettes(gsp_t *c)
{
    c->r[A1] = 0;
    c->r[B0] = 0;
    auto clear = [&](uint32_t base, unsigned words) {
        for (unsigned i = 0; i < words; ++i)
            gsp_st(c, base + i * c->fs[0], 0, 0);
    };
    clear(pool.loaded, P::PALRSIZ * P::NUMPAL / 16);
    clear(pool.transfers, P::PALTSIZ * P::NUMPALT / 16);
    return call_cpp<get_foreground_palette>(c, {{A0, pool.diagnostic}});
}

std::optional<PaletteSlot> load_game_palette(gsp_t *c, uint32_t source, unsigned depth)
{
    call_cpp<get_foreground_palette>(c, {{A0, source}}, depth);
    if (c->z) return std::nullopt;
    const auto bank = c->r[A0] / 0x101;
    return PaletteSlot{pool.loaded + bank * P::PALRSIZ, bank};
}

void reset_game_palettes(gsp_t *c) { call_cpp<init_palettes>(c); }

bool register_palette_allocation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    const auto load = s("pal_getf"), init = s("pal_init");
    if (!error.empty()) return false;
    if (!register_native_entry(load, [](gsp_t *c) { get_foreground_palette(c); return returns(c); }, "pal_getf") ||
        !register_native_entry(init, [](gsp_t *c) { init_palettes(c); return returns(c); }, "pal_init")) {
        error = "cannot register palette allocation";
        return false;
    }
    return true;
}
}
