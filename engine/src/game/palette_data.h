#pragma once
#include "game/palette.h"

namespace wwf::game {
struct PaletteAdmission {
    unsigned remaining;
    uint16_t occupied_count;
};
PaletteAdmission offer_palette_transfer(gsp_t *c, PaletteTransfer transfer);

struct PaletteAllocation {
    std::optional<PaletteSlot> slot;
    std::optional<PaletteAdmission> admission;
    std::optional<uint16_t> last_reclaim_value;
    uint32_t pool_end;
    std::optional<PaletteSlot> installed() const
    {
        return admission && !admission->remaining ? std::nullopt : slot;
    }
};
PaletteAllocation install_foreground_palette(gsp_t *c, uint32_t source);
uint16_t reclaim_unused_palettes(gsp_t *c);
uint32_t reset_palette_storage(gsp_t *c);
uint32_t palette_source(gsp_t *c, unsigned bank, uint32_t address);
void set_palette_source(gsp_t *c, unsigned bank, uint32_t address, uint32_t source);

namespace palette_storage {
struct Pool { uint32_t loaded, foreground, transfers, diagnostic; };
extern Pool pool;
struct Lists { uint32_t palettes, foreground, background, keep_ladder, ladder; };
extern Lists lists;
extern uint32_t transfers;
extern native::Probe reused, missing, reclaimed, allocated, unavailable, clean, freed, protected_slot;
void publish_transfer(gsp_t *c, uint32_t source_slot, PaletteTransfer transfer, unsigned address_bits, unsigned word_bits);
void write_colors(gsp_t *c, uint32_t destination, uint32_t value, unsigned width);
void observe_copy();
}
}
