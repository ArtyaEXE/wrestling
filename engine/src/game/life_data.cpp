// Fighter health, combo meters and match outcome rules.
#include "game/integer_math.h"
#include "game/ladder_match.h"
#include "game/life_data_state.h"
#include "game/training.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace life_data_state {
Life life;
Combo combo;
Round round;
native::Probe bucking("anyone_bucking: active buckoff"), denied("anyone_bucking: rumble"),
    protected_roster("set_all_buckoffs"), injured("is_perfect: injured teammate"),
    comeback_denied("arm_comeback_award: injured opponent"), comeback_armed("arm_comeback_award: armed"),
    shared("CHECK_COMBO_GO: royal rumble, player 2 shares player 1's meter"), instant("CHECK_COMBO_GO: instant combos"),
    counted("ADD_TO_COMBO_COUNT"), first_move("ADD_TO_COMBO_COUNT: first time for this move"),
    shared_gain("ADD_TO_COMBO_COUNT: rumble: the first player's meter"),
    full_meter("ADD_TO_COMBO_COUNT: start the flashing"), already_flashing("ADD_TO_COMBO_COUNT: full, flashing already"),
    live_pin("set_winner: a pinner"), live("set_winner: a live one"), bogus("set_winner: none alive"),
    final("set_winner: final match, counts double"), match_won("set_winner: match won"),
    timeout("set_winner: time out"), drones("set_winner: time out, the computer's team"),
    tie("set_winner: tie, last hit"), team2("set_winner: team 2 has more life"), team1("set_winner: team 1 has more life"),
    zombie("get_live_bits: dead wrestler with zombie flag");
}

namespace {
using namespace life_data_state;
using native::hit;
namespace P = eq::plyr;
namespace L = eq::lifebar_asm;
namespace G = eq::game;

uint32_t word(gsp_t *c, uint32_t address) { return read_raw(c, address, 16); }
int32_t signed_word(gsp_t *c, uint32_t address) { return static_cast<int16_t>(word(c, address)); }

uint32_t fighter_at(gsp_t *c, unsigned slot) { return wrestler_at_slot(c, life.roster + 32 * slot); }
uint32_t player_number(gsp_t *c, uint32_t fighter) { return word(c, fighter + P::PLYRNUM); }
uint32_t side_of(gsp_t *c, uint32_t fighter) { return word(c, fighter + P::PLYR_SIDE); }
bool is_dead(gsp_t *c, uint32_t fighter) { return word(c, fighter + P::PLYRMODE) == P::MODE_DEAD; }
uint32_t player_row(uint32_t player) { return life.table + player * L::PLT_SIZE; }

int32_t meter_threshold(gsp_t *c)
{
    return word(c, life.instant) ? 0 : 16;
}

struct ComboDisplay {
    uint32_t side, data, sprite;
};

ComboDisplay meter_display(gsp_t *c, uint32_t fighter)
{
    const auto side = side_of(c, fighter);
    const auto data = combo.meters + side * L::MD_SIZE;
    return {side, data, rd_long(c, data + L::MD_COMBO)};
}

bool start_meter_flash(gsp_t *c, uint32_t parent, ComboDisplay display, uint32_t track, uint32_t local,
                       unsigned caller_slots)
{
    const auto flag = combo.flag + 16 * display.side;
    if (word(c, flag)) {
        hit(already_flashing);
        return true;
    }
    hit(full_meter);
    wr_word(c, flag, 1);
    const ProcessLocals locals{display.sprite, display.data, track, local};
    auto spawn = [&](uint32_t id, uint32_t wake) {
        if (spawn_process(c, parent, id, wake, locals)) return true;
        return create_child_with_diagnostics(c, parent, id, wake, locals, caller_slots).has_value();
    };
    return spawn(G::FLASH_COMBO_PID + display.side, combo.flash) && spawn(G::SOUND_PID, combo.sound);
}

std::optional<uint32_t> first_fighter(gsp_t *c)
{
    hit(bogus);
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot)
        if (const auto fighter = fighter_at(c, slot)) return fighter;
    return std::nullopt;
}

std::optional<uint32_t> winner_before_timeout(gsp_t *c)
{
    uint32_t last_living = 0;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (!fighter || is_dead(c, fighter)) continue;
        if (word(c, fighter + P::STATUS_FLAGS) & (1u << P::B_DID_PIN)) {
            hit(live_pin);
            return fighter;
        }
        last_living = fighter;
    }
    if (last_living) {
        hit(live);
        return last_living;
    }
    return first_fighter(c);
}

struct TeamHealth {
    uint32_t total = 0, count = 0;
    int32_t average() const { return static_cast<int32_t>(unsigned_quotient(total, count).value); }
};

std::optional<uint32_t> last_hit_side(gsp_t *c)
{
    hit(tie);
    int32_t latest = 0;
    uint32_t side = 0;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (!fighter) continue;
        const auto timestamp = static_cast<int32_t>(rd_long(c, fighter + P::LAST_HIT_TIME));
        if (timestamp <= latest) continue;
        latest = timestamp;
        side = side_of(c, fighter);
    }
    if (!latest) return std::nullopt;
    return side != 0 ? 1u : 0u;
}

std::optional<uint32_t> winner_at_timeout(gsp_t *c, bool world_final, bool rumble)
{
    hit(timeout);
    if (world_final || rumble) {
        hit(drones);
        return fighter_at(c, 2);
    }
    TeamHealth left, right;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (!fighter) continue;
        auto &team = side_of(c, fighter) ? right : left;
        ++team.count;
        team.total += signed_word(c, player_row(player_number(c, fighter)) + L::PLT_LIFE);
    }
    const auto left_average = left.average(), right_average = right.average();
    std::optional<uint32_t> side;
    if (left_average != right_average) {
        const bool left_won = left_average > right_average;
        hit(left_won ? team1 : team2);
        side = left_won ? 0u : 1u;
    } else {
        side = last_hit_side(c);
    }
    if (!side) return std::nullopt;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (fighter && !is_dead(c, fighter) && side_of(c, fighter) == *side) return fighter;
    }
    return first_fighter(c);
}
}

void bind_life_data(const Symbols &s)
{
    life = {s("life_data"), s("royal_rumble"), s("instant_combos_on"), s("process_ptrs"), s("pcomeback")};
}

void bind_combo_counter(const Symbols &s)
{
    bind_life_data(s);
    bind_process_ptrs(s);
    bind_process_lists(s);
    combo = {s("meter_data"), s("COMBO_FLASH_FLAG"), s("WHICH_SIZE_BAR"), s("FLASH_COMBO"), s("DO_COMBO_SOUND")};
}

void bind_round_result(const Symbols &s)
{
    round = {s("process_ptrs"), s("match_time"), s("royal_rumble"), s("p1rounds"), s("p2rounds"), s("match_winner")};
}

uint32_t player_health(gsp_t *c, uint32_t player) { return word(c, player_row(player) + L::PLT_LIFE); }

namespace life_data_state {
uint32_t active_teams(gsp_t *c)
{
    uint32_t bits = 0;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (!fighter) continue;
        if (is_dead(c, fighter)) {
            if (!(word(c, fighter + P::STATUS_FLAGS) & P::M_ZOMBIE)) continue;
            hit(zombie);
        }
        bits |= side_of(c, fighter) ? 2u : 1u;
    }
    return bits;
}

uint32_t find_buckoff(gsp_t *c)
{
    if (word(c, life.rumble)) {
        hit(denied);
        return 0;
    }
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto fighter = fighter_at(c, slot);
        if (!fighter) continue;
        const auto flags = rd_long(c, fighter + P::STATUS_FLAGS);
        if ((flags & P::M_DO_BUCKOFF) && ((flags & P::M_NEW_BUCKOFF) || !(flags & P::M_DID_BUCKOFF))) {
            hit(bucking);
            return fighter;
        }
    }
    return 0;
}

void block_buckoffs(gsp_t *c)
{
    hit(protected_roster);
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        if (const auto fighter = fighter_at(c, slot)) {
            const auto flags = fighter + P::STATUS_FLAGS;
            wr_word(c, flags, word(c, flags) | P::M_NO_BUCKOFF);
        }
    }
}

bool unwounded_team(gsp_t *c, uint32_t fighter)
{
    if (eight_on_one(read_ladder_position(c))) return false;
    const auto side = side_of(c, fighter);
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto teammate = fighter_at(c, slot);
        if (teammate && side_of(c, teammate) == side && player_health(c, player_number(c, teammate)) != L::LIFE_MAX) {
            hit(injured);
            return false;
        }
    }
    return true;
}

void qualify_comeback(gsp_t *c, uint32_t player)
{
    if (static_cast<int32_t>(player) >= 2) return;
    for (unsigned slot = 0; slot < G::NUM_WRES; ++slot) {
        const auto opponent = fighter_at(c, slot);
        if (!opponent || side_of(c, opponent) == player) continue;
        if (signed_word(c, player_row(player_number(c, opponent)) + L::PLT_LIFE) < int32_t(L::LIFE_MAX * 80 / 100)) {
            hit(comeback_denied);
            return;
        }
    }
    hit(comeback_armed);
    wr_long(c, life.comeback + 32 * player, 1);
}

bool meter_ready(gsp_t *c, uint32_t fighter)
{
    auto player = player_number(c, fighter);
    if (word(c, life.rumble) && player == 1) {
        hit(shared);
        player = 0;
    }
    const auto threshold = meter_threshold(c);
    if (!threshold) hit(instant);
    return signed_word(c, player_row(player) + L::PLT_COMBO_SIZE) >= threshold;
}

bool award_combo(gsp_t *c, const AnimationCombo &effect)
{
    hit(counted);
    const auto history = effect.fighter + P::COMBO_START;
    const auto previous = word(c, history);
    if (!(previous & effect.move)) {
        hit(first_move);
        wr_word(c, history, previous | effect.move);
    }
    auto owner = effect.fighter;
    if (word(c, life.rumble) && static_cast<int16_t>(player_number(c, owner)) <= 1) {
        hit(shared_gain);
        owner = fighter_at(c, 0);
    }
    const auto player = player_number(c, owner);
    const auto display = meter_display(c, owner);
    const auto meter = player_row(player) + L::PLT_COMBO_SIZE;
    const auto amount = training_match() ? uint32_t(kFullCombo) : signed_word(c, meter) + 1;
    wr_word(c, meter, amount);
    if (amount >= meter_threshold(c))
        return start_meter_flash(c, effect.fighter, display, effect.track, player, effect.caller_slots + 5);
    const auto image = rd_long(c, combo.images + (uint32_t(amount) << 5));
    wr_long(c, display.sprite + eq::display::ODOFF, rd_long(c, image + eq::sys::IANIOFF));
    wr_long(c, display.sprite + eq::display::OSAG, rd_long(c, image + eq::sys::ISAG));
    return true;
}

bool request_meter_flash(gsp_t *c, uint32_t parent, uint32_t player, uint32_t local)
{
    return start_meter_flash(c, parent, meter_display(c, fighter_at(c, player)), player, local, 1);
}

std::optional<uint32_t> choose_and_record_round(gsp_t *c)
{
    static native::Probe chosen("round winner: chosen from team state");
    hit(chosen);
    const bool rumble = word(c, round.rumble) != 0;
    const auto winner = rd_long(c, round.time) ? winner_before_timeout(c)
        : winner_at_timeout(c, eight_on_one(read_ladder_position(c)), rumble);
    if (!winner) return std::nullopt;
    const bool right = side_of(c, *winner) != 0;
    const auto counter = right ? round.right_rounds : round.left_rounds;
    const bool world_final = eight_on_one(read_ladder_position(c));
    if (world_final) hit(final);
    const auto rounds = word(c, counter) + (world_final || rumble ? 2 : 1);
    wr_word(c, counter, rounds);
    if (rounds == 2) {
        hit(match_won);
        wr_word(c, round.match_winner, right ? 2 : 1);
    }
    return player_number(c, *winner);
}

} // namespace life_data_state
} // namespace wwf::game
