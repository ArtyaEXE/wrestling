#pragma once
#include "game/game.h"

namespace wwf::game {
void bind_award_totals(const Symbols &s);
bool register_award_display_data(const SymbolLookup &sym, std::string &error);
bool register_award_totals(const SymbolLookup &sym, std::string &error);
bool reset_round_awards(gsp_t *c);
bool reset_streak_awards(gsp_t *c);
bool clear_icon_total(gsp_t *c);
bool arm_streak_award(gsp_t *c);
void bind_award_icons(const Symbols &s);
bool add_round_icons(gsp_t *c);
bool add_match_icons(gsp_t *c);
bool register_award_icons(const SymbolLookup &sym, std::string &error);
bool register_award_bars(const SymbolLookup &sym, std::string &error);
bool register_award_dufus(const SymbolLookup &sym, std::string &error);
}
