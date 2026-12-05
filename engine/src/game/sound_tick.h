#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
void bind_sound_tick(const Symbols &s);
bool advance_sound_tick(gsp_t *c);
bool register_sound_tick(const SymbolLookup &sym, std::string &error);
std::optional<uint32_t> legacy_tune_target(gsp_t *c, uint32_t slot);
bool dispatch_legacy_tune(gsp_t *c, uint32_t target);
}
