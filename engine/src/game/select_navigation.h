// The wrestler-selection process keeps its grid index in A11 and its random target in process data.
#pragma once
#include "game/game.h"

namespace wwf::game {
constexpr uint32_t kSelectDestination = 0x160;
enum class CursorAction { wait, move, confirm };
CursorAction move_grid_cursor(gsp_t *c, uint32_t directions);
CursorAction step_random_cursor(gsp_t *c);
bool select_initials_pending(gsp_t *c, bool resume);
bool create_score_input(gsp_t *c, unsigned depth = 1);
bool qualify_pin_time(gsp_t *c);
int display_initial_selection(gsp_t *c);
bool begin_random_selection(gsp_t *c);
}
