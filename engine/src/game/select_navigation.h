#pragma once
#include "game/game.h"

namespace wwf::game {
// The play-mode question waits for a fresh confirmation (training, unlimited select).
inline bool wait_for_mode_confirmation = false;
constexpr uint32_t kSelectDestination = 0x160;
enum class CursorAction { wait, move, confirm };
struct RandomCursorTiming { uint32_t moves, delay; };
struct RandomSelectionPrompt { uint32_t layout, text, id_slot, id; };
CursorAction move_grid_cursor(uint32_t &slot, uint32_t directions);
CursorAction step_random_cursor(gsp_t *c, uint32_t &slot, RandomCursorTiming &timing, uint32_t target);
RandomSelectionPrompt random_selection_prompt(bool second);
RandomCursorTiming select_random_destination(gsp_t *c, uint32_t process);
bool select_initials_pending(gsp_t *c, bool resume);
bool create_score_input(gsp_t *c, unsigned depth = 1);
struct ScoreInput {
    uint32_t player, score, table, audit;
    uint32_t wake, enter_initials, lowest_score;
};
bool create_score_input(gsp_t *c, const ScoreInput &input);
bool qualify_pin_time(gsp_t *c);
int display_initial_selection(gsp_t *c);
}
