#pragma once
#include "game/game.h"

namespace wwf::game {
bool resume_match_button_wait(gsp_t *c, uint32_t parent);
bool resume_round_button_wait(gsp_t *c, uint32_t parent);
bool register_match_title(const SymbolLookup &sym, std::string &error);
}
