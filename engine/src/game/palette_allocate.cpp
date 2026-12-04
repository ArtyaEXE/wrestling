// PAL.ASM foreground allocation, reclamation and the boot palette.
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::sys;
struct { uint32_t loaded, foreground, transfers, diagnostic; } pool;
native::Probe reused("pal_getf: loaded (now)"), missing("pal_getf: not loaded yet"),
              reclaimed("pal_getf: clean full palette table"), allocated("pal_getf: loaded into a spare slot"),
              unavailable("pal_getf: allocation failed");

unsigned find_palette_index(gsp_t *c, uint32_t base, unsigned slots, uint32_t source)
{
    for (unsigned i = 0; i < slots; ++i)
        if (rd_long(c, base + i * P::PALRSIZ) == source) return i;
    return slots;
}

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

void bind_palette_allocation(const Symbols &s)
{
    bind_palette_lists(s);
    bind_palette_queue(s);
    pool = {s("PALRAM"), s("PALFRAM"), s("PALTRAM"), s("DIAGP")};
}

uint32_t allocate_foreground_palette(gsp_t *c, uint32_t source)
{
    const auto existing = find_palette_index(c, pool.loaded, P::NUMPAL, source);
    if (existing != P::NUMPAL) {
        native::hit(reused);
        return existing * 0x101;
    }

    native::hit(missing);
    auto free = find_palette_index(c, pool.foreground, P::NMFPAL, 0);
    if (free == P::NMFPAL) {
        native::hit(reclaimed);
        reclaim_unused_palettes(c);
        free = find_palette_index(c, pool.foreground, P::NMFPAL, 0);
    }
    if (free != P::NMFPAL) {
        const auto bank = P::NUMPAL - P::NMFPAL + free;
        const auto count = gsp_rd(c, source, 16);
        if (queue_palette_transfer(c, source + 16, bank << 8, count)) {
            native::hit(allocated);
            wr_long(c, pool.foreground + free * P::PALRSIZ, source);
            return bank * 0x101;
        }
    }
    native::hit(unavailable);
    return 0;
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

bool register_palette_allocation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    const auto load = s("pal_getf"), init = s("pal_init");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(load, [](gsp_t *c) { get_foreground_palette(c); return returns(c); }, "pal_getf") ||
        !gsp_native_register_entry(init, [](gsp_t *c) { init_palettes(c); return returns(c); }, "pal_init")) {
        error = "cannot register palette allocation";
        return false;
    }
    return true;
}
}
