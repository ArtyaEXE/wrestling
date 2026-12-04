#pragma once
#include "game/game.h"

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
void clean_palettes(gsp_t *c);
void reclaim_unused_palettes(gsp_t *c);
bool register_palette_lists(const SymbolLookup &sym, std::string &error);
void bind_palette_queue(const Symbols &s);
void queue_palette(gsp_t *c);
bool queue_palette_transfer(gsp_t *c, uint32_t source, uint32_t destination, uint32_t count);
void transfer_palettes(gsp_t *c);
bool register_palette_queue(const SymbolLookup &sym, std::string &error);
}
