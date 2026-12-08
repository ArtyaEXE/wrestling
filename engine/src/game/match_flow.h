#pragma once
#include "game/game.h"

namespace wwf::game
{
void knockout_drones(gsp_t *c, uint32_t processes);
void bind_round_times(const Symbols &s);
bool store_round_time(gsp_t *c);
bool store_total_match_time(gsp_t *c);
void bind_match_results(const Symbols &s);
bool increment_streaks(gsp_t *c);
void bind_screen_lines(const Symbols &s);
int start_game_flow(gsp_t *c);
int resume_game_flow(gsp_t *c);
// The pregame prompt's way out without the ladder screen: the normal pair presentation, then the match (training).
int close_pregame_to_match(gsp_t *c);
int start_match_selection(gsp_t *c, bool buyin);
int finish_match_selection(gsp_t *c, uint32_t following_pc);
int finish_match_pin_time(gsp_t *c, uint32_t following_pc);
int finish_match_bout(gsp_t *c, uint32_t following_pc);
int finish_damage_summary(gsp_t *c, uint32_t following_pc);
int finish_fireworks(gsp_t *c, uint32_t following_pc);
int finish_winner_story(gsp_t *c, uint32_t following_pc);
int finish_champion_screen(gsp_t *c, uint32_t following_pc);
int finish_ending_credits(gsp_t *c, uint32_t following_pc);
int check_match_pin_time(gsp_t *c);
int start_match_bout(gsp_t *c);
int show_match_damage(gsp_t *c);
void record_match_result(gsp_t *c);
bool loser_voice(gsp_t *c);
int start_belt_prompt(gsp_t *c, MatchPromptExit exit);
int finish_belt_prompt(gsp_t *c, MatchPromptExit exit);
int finish_pregame(gsp_t *c, uint32_t following_pc);
bool restore_match_choice_entry(gsp_t *c);
bool resume_match_choice(gsp_t *c);
int finish_match_choice(gsp_t *c);
int move_ladder_doors(gsp_t *c, PanelTransition transition);
int move_screen_lines(gsp_t *c, PanelTransition transition);
void bind_panel_returns(const Symbols &s);
bool prepare_panel_transition(gsp_t *c, PanelTransition transition);
const PanelTransition *resume_panel_transition(gsp_t *c, bool doors);
int finish_panel_transition(gsp_t *c, const PanelTransition &transition);
int finish_hints_panels(gsp_t *c, bool opening);
int finish_gameplay_panels(gsp_t *c);
int finish_progress_opening(gsp_t *c, uint32_t image_task);
int finish_selected_lines(gsp_t *c);
int finish_selected_doors(gsp_t *c);
int start_ending_credits(gsp_t *c);
int start_fireworks(gsp_t *c);
int start_winner_story(gsp_t *c);
int start_champion_screen(gsp_t *c);
bool resume_ladder_opening(gsp_t *c, uint32_t parent);
int start_game_over(gsp_t *c);
int start_shared_backdrop(gsp_t *c, NestedScreenExit exit);
int finish_game_over_backdrop(gsp_t *c);
int finish_hidden_backdrop(gsp_t *c);
int finish_championship(gsp_t *c);
int enter_attract_mode(gsp_t *c);
int start_progress_page(gsp_t *c);
int finish_pregame_wipe(gsp_t *c);
bool register_game_flow(const SymbolLookup &sym, std::string &error);
bool register_celebration(const SymbolLookup &sym, std::string &error);
bool register_champion_screen(const SymbolLookup &sym, std::string &error);

// PUSHP/PULLP of a register list uses full longs on the process stack.
inline void save_process_registers(gsp_t *c, std::initializer_list<Reg> registers)
{
    if (registers.size() == 1) {
        c->r[A12] -= c->fs[1];
        store_field(c, c->r[A12], 1, c->r[*registers.begin()]);
        return;
    }
    for (auto reg : registers) {
        c->r[A12] -= 32;
        wr_long(c, c->r[A12], c->r[reg]);
    }
}
inline void restore_process_registers(gsp_t *c, std::initializer_list<Reg> reverse_order)
{
    if (reverse_order.size() == 1) {
        auto &value = c->r[*reverse_order.begin()];
        value = load_field(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        set_result_flags(c, value);
        return;
    }
    for (auto reg : reverse_order) {
        c->r[reg] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
}
inline int return_to_match_flow(gsp_t *c, uint32_t following_pc)
{
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = following_pc;
    return resume_game_flow(c);
}
} // namespace wwf::game
