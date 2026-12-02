#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ScoreTable { intercontinental, world, tag, pin, streak };
void validate_score_table(gsp_t *c, uint32_t descriptor, uint32_t bad_audit);
bool show_score_page(gsp_t *c, ScoreTable table, uint32_t parent);
bool resume_score_button_wait(gsp_t *c, uint32_t parent);
bool resume_score_dissolve(gsp_t *c, uint32_t parent);
bool register_score_attract(const SymbolLookup &, std::string &);
bool register_high_scores(const SymbolLookup &sym, std::string &error);
}
