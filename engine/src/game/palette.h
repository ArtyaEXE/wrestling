#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
void bind_palette_allocation(const Symbols &s);
struct PaletteSlot {
    uint32_t address;
    unsigned bank;
    uint32_t color_map() const { return bank * 0x101; }
};
std::optional<PaletteSlot> load_game_palette(gsp_t *c, uint32_t source, unsigned reference_depth = 1);
inline uint32_t load_palette_color(gsp_t *c, uint32_t source, unsigned reference_depth = 1)
{
    const auto slot = load_game_palette(c, source, reference_depth);
    return slot ? slot->color_map() : 0;
}
uint32_t allocate_foreground_palette(gsp_t *c, uint32_t source);
void reset_game_palettes(gsp_t *c);
bool register_palette_allocation(const SymbolLookup &sym, std::string &error);
void bind_palette_lists(const Symbols &s);
bool register_palette_fades(const SymbolLookup &sym, std::string &error);
bool register_palette_cycles(const SymbolLookup &sym, std::string &error);
std::optional<PaletteSlot> find_palette_slot(gsp_t *c, uint32_t source);
void clean_game_palettes(gsp_t *c);
bool register_palette_lists(const SymbolLookup &sym, std::string &error);
void bind_palette_queue(const Symbols &s);
struct PaletteTransfer { uint32_t source, destination, colors; };
bool queue_palette_transfer(gsp_t *c, uint32_t source, uint32_t destination, uint32_t count);
void transfer_pending_palettes(gsp_t *c);
bool register_palette_queue(const SymbolLookup &sym, std::string &error);

// Used by the generated move decoder and the translated reference ABI.
bool get_foreground_palette(gsp_t *c);
}
