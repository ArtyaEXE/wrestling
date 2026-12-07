#pragma once
#include "game/game.h"
#include <optional>

namespace wwf::game {
struct ProcessLocals;
struct ProcessTask;
constexpr uint32_t kLifebarNameZ = 203; // LIFEBAR.ASM name_z
void bind_wrestler_life(const Symbols &s);
bool init_wrestler_life(gsp_t *c);
void bind_combo_message(const Symbols &s);
void bind_combo_display(const Symbols &s);
bool combo_message(gsp_t *c);
bool clear_combo_from_registers(gsp_t *c);
void reset_combo_display(gsp_t *c, uint32_t side, uint32_t number, uint32_t owner);
void bind_reversal_message(const Symbols &s);
bool show_hold_reversal(gsp_t *c);
bool show_move_reversal(gsp_t *c, uint32_t fighter);
bool init_round_life(gsp_t *c);
void bind_round_life(const Symbols &s);
void bind_starting_health(const Symbols &s);
bool initialize_match_health(gsp_t *c);
void bind_meter_display(const Symbols &s);
bool advance_displayed_life(gsp_t *c);
bool update_health_sprite(gsp_t *c);
bool clear_wrestler_lifebar(gsp_t *c);
bool rewire_meter(gsp_t *c);
bool register_meter_display(const SymbolLookup &sym, std::string &error);
void bind_win_streaks(const Symbols &s);
bool draw_win_streaks(gsp_t *c);
bool register_win_streaks(const SymbolLookup &sym, std::string &error);
void bind_credit_panel(const Symbols &s);
bool redraw_credit_panel(gsp_t *c);
bool start_credit_panel(gsp_t *c);
bool register_credit_panel(const SymbolLookup &sym, std::string &error);
bool register_meter_process(const SymbolLookup &sym, std::string &error);
bool register_meter_watch(const SymbolLookup &sym, std::string &error);
void move_bonus_message_group(gsp_t *c, const ProcessTask &task, bool entering);
bool register_bonus_message(const SymbolLookup &sym, std::string &error);
bool register_message_motion(const SymbolLookup &sym, std::string &error);
void bind_health_adjustment(const Symbols &s);
bool adjust_health(gsp_t *c);
bool apply_strike_health(gsp_t *c, uint32_t player, uint32_t attacker, int32_t damage);
// Empty on failure, otherwise whether the damage left the player with no health.
std::optional<bool> apply_environment_damage(gsp_t *c, uint32_t player, int32_t damage);
bool register_health_adjustment(const SymbolLookup &sym, std::string &error);
uint32_t wrestler_bucking(gsp_t *c);
bool get_health(gsp_t *c);  // true: the health left in a0 is not zero (the Z the callers test)
uint32_t read_player_health(gsp_t *c, uint32_t player);
uint32_t read_player_health_answer(gsp_t *c, uint32_t player, bool &answer);
bool get_health_both(gsp_t *c, bool &has_health, bool &carry);
uint32_t player_health(gsp_t *c, uint32_t player);
void prevent_buckoffs(gsp_t *c);
bool check_perfect_match(gsp_t *c, uint32_t fighter);
void bind_match_timer(const Symbols &s);
uint32_t live_teams(gsp_t *c);
bool register_live_roster(const Symbols &s);
bool replace_wins(gsp_t *c);
void bind_life_data(const Symbols &s);
void arm_comeback(gsp_t *c, uint32_t player);
void bind_combo_counter(const Symbols &s);
bool flash_player_meter(gsp_t *c, uint32_t parent, uint32_t player, uint32_t local);
struct AnimationCombo {
    uint32_t fighter, victim, move, pc, track;
    unsigned caller_slots;
};
bool add_animation_combo(gsp_t *c, const AnimationCombo &combo);
bool register_combo_counter(const SymbolLookup &sym, std::string &error);
bool clear_wrestler_combo(gsp_t *c);
bool check_combo_meter(gsp_t *c);  // true: the meter reached the threshold (signed GE)
bool check_legacy_combo_meter(gsp_t *c, uint32_t fighter);
bool combo_available(gsp_t *c, uint32_t fighter);
bool register_life_data(const SymbolLookup &sym, std::string &error);
bool register_lifebar_messages(const SymbolLookup &sym, std::string &error);
bool register_combat_messages(const SymbolLookup &sym, std::string &error);
bool register_lifebar_sparkles(const SymbolLookup &sym, std::string &error);
bool register_lifebar_round_end(const SymbolLookup &sym, std::string &error);
void bind_round_result(const Symbols &s);
std::optional<uint32_t> decide_round(gsp_t *c);
bool register_round_result(const Symbols &s);
int start_end_slide(gsp_t *c, RoundSlideExit exit, const ProcessTask &task);
int resume_end_round_slide(gsp_t *c, RoundSlideExit exit);
std::optional<RoundSlideExit> read_legacy_round_slide_return(uint32_t parent);
uint32_t legacy_round_hint_return();
int resume_after_round_hint(gsp_t *c);
int look_for_next_round(gsp_t *c);  // lifebar_messages.cpp: JRUC LOOK_FOR_IT
}
