// PAL.ASM foreground allocation, reclamation and the boot palette.
#include "game/palette_data.h"
#include "machine/machine.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace palette_storage {
Pool pool;
native::Probe reused("pal_getf: loaded (now)"), missing("pal_getf: not loaded yet"),
              reclaimed("pal_getf: clean full palette table"), allocated("pal_getf: loaded into a spare slot"),
              unavailable("pal_getf: allocation failed");
}
namespace {
namespace P = eq::sys;
using namespace palette_storage;

std::optional<PaletteSlot> free_foreground_slot(gsp_t *c)
{
    for (unsigned i = 0; i < P::NMFPAL; ++i) {
        const auto address = pool.foreground + i * P::PALRSIZ;
        const auto bank = P::NUMPAL - P::NMFPAL + i;
        if (!palette_source(c, bank, address)) return PaletteSlot{address, bank};
    }
    return std::nullopt;
}
}

void bind_palette_allocation(const Symbols &s)
{
    bind_palette_lists(s);
    bind_palette_queue(s);
    pool = {s("PALRAM"), s("PALFRAM"), s("PALTRAM"), s("DIAGP")};
}

PaletteAllocation install_foreground_palette(gsp_t *c, uint32_t source)
{
    PaletteAllocation result{};
    result.pool_end = pool.foreground + P::NMFPAL * P::PALRSIZ;
    result.slot = find_palette_slot(c, source);
    if (result.slot) {
        native::hit(reused);
        return result;
    }

    native::hit(missing);
    result.slot = free_foreground_slot(c);
    if (!result.slot) {
        native::hit(reclaimed);
        result.last_reclaim_value = reclaim_unused_palettes(c);
        result.slot = free_foreground_slot(c);
    }
    if (result.slot) {
        const auto &slot = *result.slot;
        result.admission = offer_palette_transfer(c, {source + 16, slot.bank << 8, read_raw(c, source, 16)});
        if (result.admission->remaining) {
            native::hit(allocated);
            set_palette_source(c, slot.bank, slot.address, source);
            return result;
        }
    }
    native::hit(unavailable);
    return result;
}

uint32_t allocate_foreground_palette(gsp_t *c, uint32_t source)
{
    const auto slot = install_foreground_palette(c, source).installed();
    return slot ? slot->color_map() : 0;
}

uint32_t reset_palette_storage(gsp_t *c)
{
    if (c->palette_ram_base) {
        machine::machine_of(c)->palettes = {};
        return pool.diagnostic;
    }
    for (unsigned i = 0; i < P::NUMPAL; ++i) wr_long(c, pool.loaded + i * P::PALRSIZ, 0);
    for (unsigned i = 0; i < P::NUMPALT; ++i) {
        const auto slot = pool.transfers + i * P::PALTSIZ;
        wr_long(c, slot, 0);
        wr_long(c, slot + 32, 0);
    }
    return pool.diagnostic;
}
}
