#pragma once
#include "game/game.h"

namespace wwf::game {
bool prepare_award_rows(gsp_t *c);
bool offset_bonus_text(gsp_t *c);
bool prepare_icon_strip(gsp_t *c);
bool accumulate_round(gsp_t *c);
bool combine_match_awards(gsp_t *c);
bool total_match_icons(gsp_t *c);
bool quick_victory(gsp_t *c);
bool defeated_human(gsp_t *c);
bool comeback_victory(gsp_t *c);
bool redeem_streak(gsp_t *c);
void bind_award_totals(const Symbols &s);
void bind_award_display_data(const Symbols &s);
void apply_match_powerups(gsp_t *c);
bool register_award_display_data(const SymbolLookup &sym, std::string &error);
bool register_award_totals(const SymbolLookup &sym, std::string &error);
bool reset_round_awards(gsp_t *c);
bool reset_streak_awards(gsp_t *c);
bool clear_icon_total(gsp_t *c);
bool arm_streak_award(gsp_t *c);
void bind_award_icons(const Symbols &s);
bool add_round_icons(gsp_t *c);
bool add_match_icons(gsp_t *c);
// RND_AWARD and MATCH_AWARD save A0 and A10 using field 1.
template<bool (*Add)(gsp_t *)>
bool credit_wrestler(gsp_t *c, uint32_t wrestler, uint32_t award)
{
    save_register(c, c->r[A0]);
    save_register(c, c->r[A10]);
    if (!call_cpp<Add>(c, {{A0, wrestler}, {A10, award}})) return false;
    c->r[A10] = restore_register(c);
    c->r[A0] = restore_register(c);
    return true;
}

bool register_award_icons(const SymbolLookup &sym, std::string &error);
bool register_award_bars(const SymbolLookup &sym, std::string &error);
void bind_bonus_icons(const Symbols &s);
bool remove_progress_icons(gsp_t *c);
bool draw_progress_icons(gsp_t *c);
bool delete_bonus_icons(gsp_t *c);
bool draw_bonus_icons(gsp_t *c);
bool register_award_dufus(const SymbolLookup &sym, std::string &error);
}
