#pragma once
#include "game/lifebar.h"

namespace wwf::game::life_data_state {
struct Life { uint32_t table, rumble, instant, roster, comeback; };
struct Combo { uint32_t meters, flag, images, flash, sound; };
struct Round { uint32_t roster, time, rumble, left_rounds, right_rounds, match_winner; };
extern Life life;
extern Combo combo;
extern Round round;
extern native::Probe bucking, denied, protected_roster, injured, comeback_denied, comeback_armed, shared, instant;
extern native::Probe counted, first_move, shared_gain, full_meter, already_flashing;
extern native::Probe live_pin, live, bogus, final, match_won, timeout, drones, tie, team2, team1, zombie;

uint32_t active_teams(gsp_t *c);
uint32_t find_buckoff(gsp_t *c);
void block_buckoffs(gsp_t *c);
bool unwounded_team(gsp_t *c, uint32_t fighter);
void qualify_comeback(gsp_t *c, uint32_t player);
bool meter_ready(gsp_t *c, uint32_t fighter);
bool award_combo(gsp_t *c, const AnimationCombo &effect);
bool request_meter_flash(gsp_t *c, uint32_t parent, uint32_t player, uint32_t local);
std::optional<uint32_t> choose_and_record_round(gsp_t *c);
}
