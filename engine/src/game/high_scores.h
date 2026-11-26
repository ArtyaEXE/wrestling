#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ScoreTable { intercontinental, world, tag, pin, streak };
bool draw_score_page(gsp_t *c, ScoreTable table);
bool register_high_scores(const SymbolLookup &sym, std::string &error);
}
