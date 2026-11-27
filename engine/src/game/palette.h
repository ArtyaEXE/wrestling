#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_palette_lists(const Symbols &s);
void clean_palettes(gsp_t *c);
bool register_palette_lists(const SymbolLookup &sym, std::string &error);
void bind_palette_queue(const Symbols &s);
void queue_palette(gsp_t *c);
void transfer_palettes(gsp_t *c);
bool register_palette_queue(const SymbolLookup &sym, std::string &error);
}
