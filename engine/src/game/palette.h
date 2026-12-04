#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
void bind_palette_allocation(const Symbols &s);
bool get_foreground_palette(gsp_t *c);
uint32_t allocate_foreground_palette(gsp_t *c, uint32_t source);
bool init_palettes(gsp_t *c);
bool register_palette_allocation(const SymbolLookup &sym, std::string &error);
void bind_palette_lists(const Symbols &s);
bool register_palette_fades(const SymbolLookup &sym, std::string &error);
bool register_palette_cycles(const SymbolLookup &sym, std::string &error);
void find_palette(gsp_t *c);
struct PaletteSlot { uint32_t address; unsigned bank; };
std::optional<PaletteSlot> find_palette_slot(gsp_t *c, uint32_t source);
void clean_palettes(gsp_t *c);
void reclaim_unused_palettes(gsp_t *c);
bool register_palette_lists(const SymbolLookup &sym, std::string &error);
void bind_palette_queue(const Symbols &s);
void queue_palette(gsp_t *c);
bool queue_palette_transfer(gsp_t *c, uint32_t source, uint32_t destination, uint32_t count);
void transfer_pending_palettes(gsp_t *c);
void write_palette_colors(gsp_t *c, uint32_t destination, uint32_t value, unsigned width);
void observe_palette_copy();
bool register_board_palette_transfer(const Symbols &s, std::string &error);
bool register_palette_queue(const SymbolLookup &sym, std::string &error);
}
