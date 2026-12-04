#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_ladder_match(const Symbols &s);
struct LadderPosition {
    uint32_t belt, current, last;
};
LadderPosition read_ladder_position(gsp_t *c);
bool final_ladder_match(LadderPosition position);
bool eight_on_one(LadderPosition position);
// The address-based entries also expose their result in A14 and the flags.
bool final_ladder_match(gsp_t *c);
bool eight_on_one(gsp_t *c);
bool register_ladder_match(const SymbolLookup &sym, std::string &error);
}
