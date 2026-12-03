#pragma once
#include "game/game.h"

namespace wwf::game {
bool register_coffin_finish(const SymbolLookup &sym, std::string &error);
using CoffinAnimationCallback = bool (*)(gsp_t *);
void bind_coffin_animation(const Symbols &s);
CoffinAnimationCallback coffin_animation_callback(uint32_t address);
}
