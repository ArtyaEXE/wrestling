#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_sound_effects(const Symbols &s);
bool stop_sound_channels(gsp_t *c);
bool play_sound_effect(gsp_t *c);
bool play_flame_sound(gsp_t *c);
bool play_move_sound(gsp_t *c, uint32_t wrestler, uint32_t sound);
bool play_table_sound(gsp_t *c);
bool play_wrestler_sound(gsp_t *c);
bool register_sound_effects(const SymbolLookup &sym, std::string &error);
}
