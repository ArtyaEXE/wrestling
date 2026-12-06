#pragma once
#include "game/game.h"

namespace wwf::game {
struct HoldReversal {
    uint32_t punch, punch_and_kick, total, immobilize;
    bool enough_presses() const { return static_cast<int32_t>(total) >= 18; }
    bool can_reverse() const { return enough_presses() && !immobilize; }
};
HoldReversal read_hold_reversal(gsp_t *c, uint32_t wrestler);
uint32_t reverse_hold(gsp_t *c, uint32_t wrestler);
bool check_hold_reversal(gsp_t *c);
bool check_move_hold_reversal(gsp_t *c, bool &reversed);
bool check_move_hold_reversal(gsp_t *c);
bool register_hold_reversal(const SymbolLookup &sym, std::string &error);
}
