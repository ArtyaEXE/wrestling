#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_rope_process(const SymbolLookup &sym,std::string &error);
void bind_rope_commands(const Symbols &s);
bool send_rope_command(gsp_t *c);
bool set_rope_depth(gsp_t *c);
bool register_rope_commands(const SymbolLookup &sym,std::string &error);
void bind_rope_animation(const Symbols &s);
bool update_rope(gsp_t *c);
bool register_rope_animation(const SymbolLookup &sym,std::string &error);
}
