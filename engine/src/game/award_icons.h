#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
bool prepare_award_rows(gsp_t *c);
unsigned build_award_rows(gsp_t *c, uint32_t counters, uint32_t rows);
bool offset_bonus_text(gsp_t *c);
void align_award_bar_icons(gsp_t *c, uint32_t first_optional_icon, bool right);
bool prepare_icon_strip(gsp_t *c);
bool accumulate_round(gsp_t *c);
bool combine_match_awards(gsp_t *c);
void normalize_match_awards(gsp_t *c);
bool total_match_icons(gsp_t *c);
void credit_match_icons(gsp_t *c, unsigned side);
bool quick_victory(gsp_t *c);
bool defeated_human(gsp_t *c);
bool comeback_victory(gsp_t *c);
bool redeem_streak(gsp_t *c);
void bind_award_totals(const Symbols &s);
void bind_award_display_data(const Symbols &s);
void apply_match_powerups(gsp_t *c);
struct ActivePowerups { uint32_t left, right, shared; };
ActivePowerups apply_requested_powerups(gsp_t *c);
bool register_award_display_data(const SymbolLookup &sym, std::string &error);
bool register_award_totals(const SymbolLookup &sym, std::string &error);
bool reset_round_awards(gsp_t *c);
bool reset_streak_awards(gsp_t *c);
void clear_streak_awards(gsp_t *c, uint32_t table);
bool clear_icon_total(gsp_t *c);
void arm_streak_award(gsp_t *c, uint32_t streak, uint32_t side, uint32_t process_stack);
void bind_award_icons(const Symbols &s);
enum class AwardScope { round, match };
struct AwardCounter { uint32_t address; int previous, increment; };
std::optional<AwardCounter> read_award_counter(gsp_t *c, uint32_t player, uint32_t wrestler, uint32_t award,
                                               AwardScope scope);
void grant_award(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope);
void grant_round_victory_awards(gsp_t *c, uint32_t wrestler);
bool add_round_icons(gsp_t *c);
bool credit_wrestler(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope);

bool register_award_icons(const SymbolLookup &sym, std::string &error);
bool register_award_bars(const SymbolLookup &sym, std::string &error);
void bind_bonus_icons(const Symbols &s);
bool remove_progress_icons(gsp_t *c);
bool draw_progress_icons(gsp_t *c);
bool delete_bonus_icons(gsp_t *c);
bool draw_bonus_icons(gsp_t *c);
bool register_award_dufus(const SymbolLookup &sym, std::string &error);
}
