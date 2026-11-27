#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_crowd_tracks(const Symbols &s);
bool advance_crowd_track(gsp_t *c);
bool register_crowd_tracks(const SymbolLookup &sym, std::string &error);
}
