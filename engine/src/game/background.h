#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_background_scene(const Symbols &s);
bool update_main_background(gsp_t *c);
bool register_background_scene(const SymbolLookup &sym,std::string &error);
void bind_background_blocks(const Symbols &s);
bool add_background_block(gsp_t *c);
bool add_background_block_full(gsp_t *c, bool *full);
bool first_background_block(gsp_t *c);
bool discard_background_blocks(gsp_t *c);
bool register_background_blocks(const SymbolLookup &sym, std::string &error);
}
