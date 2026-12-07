#pragma once
#include "game/game.h"

namespace wwf::game {
enum class ScoreTable { intercontinental, world, tag, pin, streak };
void bind_score_tables(const Symbols &s);
void inits_dirty(gsp_t *c);
bool inits_dirty_value(gsp_t *c);
bool cursor_position(gsp_t *c);
bool initials_string(gsp_t *c);
bool letter_grid(gsp_t *c);
bool check_score(gsp_t *c);
bool cycle_colours(gsp_t *c);
bool tenths_to_text(gsp_t *c);
void bind_score_rows(const Symbols &s);
bool draw_championship_row(gsp_t *c);
bool draw_tag_score_row(gsp_t *c);
bool draw_pin_score_row(gsp_t *c);
bool draw_streak_score_row(gsp_t *c);
bool append_inter_row(gsp_t *c);
bool append_world_row(gsp_t *c);
bool colour_cycle_blue(gsp_t *c);
bool colour_cycle_ruby(gsp_t *c);
uint32_t store_score_checksum(gsp_t *c, uint32_t row);
struct ScoreValidation {
    uint32_t base, last, index, pass;
    bool valid;
};
ScoreValidation repair_score_table(gsp_t *c, uint32_t descriptor, uint32_t bad_audit);
void publish_score_validation(gsp_t *c, uint32_t descriptor, const ScoreValidation &result);
bool validate_score_table(gsp_t *c, uint32_t descriptor, uint32_t bad_audit);
bool show_score_page(gsp_t *c, ScoreTable table, uint32_t parent);
bool resume_score_button_wait(gsp_t *c, uint32_t parent);
enum class ButtonWaitExit;
int finish_score_button_wait(gsp_t *c, ButtonWaitExit exit);
bool resume_score_dissolve(gsp_t *c, uint32_t parent);
enum class AttractExit;
int finish_score_dissolve(gsp_t *c, AttractExit exit);
int start_score_attract(gsp_t *c);
int resume_attract_after_scores(gsp_t *c);
int enter_score_initials(gsp_t *c, uint32_t address);
bool register_score_attract(const SymbolLookup &, std::string &);
bool register_high_scores(const SymbolLookup &sym, std::string &error);
}
