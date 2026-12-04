#include "game/life_data_state.h"

namespace wwf::game {

uint32_t live_teams(gsp_t *c) { return life_data_state::active_teams(c); }
uint32_t wrestler_bucking(gsp_t *c) { return life_data_state::find_buckoff(c); }
void prevent_buckoffs(gsp_t *c) { life_data_state::block_buckoffs(c); }
bool check_perfect_match(gsp_t *c, uint32_t fighter) { return life_data_state::unwounded_team(c, fighter); }
void arm_comeback(gsp_t *c, uint32_t player) { life_data_state::qualify_comeback(c, player); }
bool combo_available(gsp_t *c, uint32_t fighter) { return life_data_state::meter_ready(c, fighter); }

bool add_animation_combo(gsp_t *c, const AnimationCombo &combo) { return life_data_state::award_combo(c, combo); }

bool flash_player_meter(gsp_t *c, uint32_t parent, uint32_t player, uint32_t local)
{
    return life_data_state::request_meter_flash(c, parent, player, local);
}

std::optional<uint32_t> decide_round(gsp_t *c) { return life_data_state::choose_and_record_round(c); }

bool register_life_data(const SymbolLookup &sym, std::string &error)
{
    bind_life_data({sym, error});
    return error.empty();
}

bool register_combo_counter(const SymbolLookup &sym, std::string &error)
{
    bind_combo_counter({sym, error});
    return error.empty();
}

bool register_round_result(const Symbols &) { return true; }
bool register_live_roster(const Symbols &) { return true; }

} // namespace wwf::game
