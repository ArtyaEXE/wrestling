// Address-based lifebar routines for the reference executable.
#include "game/integer_math.h"
#include "game/ladder_match.h"
#include "game/life_data_state.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
using namespace life_data_state;
namespace {
namespace L = eq::lifebar_asm;
namespace G = eq::game;
uint32_t word(gsp_t *c, uint32_t at) { return rd_word(c, at); }

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return c->z;
}
}
namespace {
namespace P = eq::plyr;
uint32_t observe_load(gsp_t *c, uint32_t address, int field)
{
    const auto value = gsp_ld(c, address, field);
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

} // namespace

void prevent_buckoffs(gsp_t *c)
{
    native::hit(protected_roster);
    auto &r = c->r;
    r[A0] = life.roster;
    for (r[A1] = eq::game::NUM_WRES; r[A1]; --r[A1]) {
        r[A2] = observe_load(c, r[A0], 1);
        r[A0] += c->fs[1];
        if (r[A2]) {
            r[A14] = observe_load(c, r[A2] + P::STATUS_FLAGS, 0) | P::M_NO_BUCKOFF;
            c->z = 0;
            gsp_st(c, r[A2] + P::STATUS_FLAGS, 0, r[A14]);
        }
    }
}

bool check_perfect_match(gsp_t *c, uint32_t fighter)
{
    if (eight_on_one(c)) { c->c = 0; return false; }
    const auto team = rd_word(c, fighter + P::PLYR_SIDE);
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
        const auto w = observe_load(c, life.roster + i * c->fs[1], 1);
        if (!w) continue;
        c->r[A14] = rd_word(c, w + P::PLYR_SIDE);
        gsp_sub(c, c->r[A14], team, 0);
        if (!c->z) continue;
        const auto health = read_player_health(c, rd_word(c, w + P::PLYRNUM));
        gsp_sub(c, health, L::LIFE_MAX, 0);
        if (!c->z) {
            native::hit(injured);
            c->c = 0;
            return false;
        }
    }
    c->c = 1;
    return true;
}

uint32_t wrestler_bucking(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = observe_load(c, life.rumble, 0);
    if (r[A14]) native::hit(denied);
    else {
        r[A0] = life.roster;
        for (r[A1] = eq::game::NUM_WRES; r[A1]; --r[A1]) {
            r[A2] = observe_load(c, r[A0], 1);
            r[A0] += c->fs[1];
            if (!r[A2]) continue;
            const auto flags = r[A14] = observe_load(c, r[A2] + P::STATUS_FLAGS, 1);
            if ((flags & P::M_DO_BUCKOFF) && ((flags & P::M_NEW_BUCKOFF) || !(flags & P::M_DID_BUCKOFF))) {
                native::hit(bucking);
                r[A0] = r[A2];
                GSP_NZ(c, r[A0]);
                return r[A0];
            }
        }
    }
    r[A0] = 0;
    c->z = 1;
    return 0;
}

// AWARD.ASM: a human can earn the comeback award if every active opponent has at least 80% health.
void arm_comeback(gsp_t *c, uint32_t player)
{
    auto &r = c->r;
    gsp_sub(c, player, 2, 0);
    if (!(c->n ^ c->v)) return;
    r[A8] = life.roster;
    for (r[A9] = eq::game::NUM_WRES; r[A9]; --r[A9]) {
        r[A0] = observe_load(c, r[A8], 1);
        r[A8] += c->fs[1];
        if (!r[A0]) continue;
        r[A14] = rd_word(c, r[A0] + P::PLYR_SIDE);
        if (!gsp_sub(c, player, r[A14], 0)) continue;
        const auto health = read_player_health(c, rd_word(c, r[A0] + P::PLYRNUM));
        gsp_sub(c, health, L::LIFE_MAX * 80 / 100, 0);
        if (c->n ^ c->v) {
            native::hit(comeback_denied);
            return;
        }
    }
    native::hit(comeback_armed);
    const bool narrow = c->fs[1] != 32;
    if (narrow) {
        save_register(c, r[A0]);
        save_register(c, r[A10]);
    }
    const auto slot = gsp_add(c, player * 32, life.comeback, 0);
    gsp_st(c, slot, 1, 1);
    if (narrow) {
        r[A10] = restore_register(c);
        r[A0] = restore_register(c);
    } else {
        set_result_flags(c, r[A0]);
    }
}


bool combo_available(gsp_t *c, uint32_t fighter) { return check_legacy_combo_meter(c, fighter); }

bool register_life_data(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_life_data(s);
    bind_ladder_match(s);
    const auto buck = s("anyone_bucking"), prevent = s("set_all_buckoffs"), perfect = s("is_perfect");
    const auto health = s("get_health"), combo = s("CHECK_COMBO_GO"), arm = s("arm_comeback_award");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(arm, [](gsp_t *c){ arm_comeback(c, c->r[A10]); return returns(c); }, "arm_comeback_award") ||
        !gsp_native_register_entry(buck, [](gsp_t *c) { wrestler_bucking(c); return returns(c); }, "anyone_bucking") ||
        !gsp_native_register_entry(prevent, [](gsp_t *c) { prevent_buckoffs(c); return returns(c); }, "set_all_buckoffs") ||
        !gsp_native_register_entry(perfect, [](gsp_t *c) { check_perfect_match(c, c->r[A10]); return returns(c); }, "is_perfect") ||
        !gsp_native_register_entry(health, [](gsp_t *c) { get_health(c); return returns(c); }, "get_health") ||
        !gsp_native_register_entry(combo, [](gsp_t *c) { check_combo_meter(c); return returns(c); }, "CHECK_COMBO_GO")) {
        error = "cannot register health and combo meter queries";
        return false;
    }
    return true;
}

namespace {
void get_meter_sprite(gsp_t *c)
{
    c->r[A9] = combo.meters + gsp_zext(c->r[A1], c->fs[1]) * L::MD_SIZE;
    c->r[A8] = gsp_ld(c, c->r[A9] + L::MD_COMBO, 1);
}

bool start_combo_flash(gsp_t *c)
{
    auto &r = c->r;
    const auto flag = gsp_add(c, combo.flag, r[A1] << 4, 0);
    r[A0] = rd_word(c, flag);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    if (r[A0]) {
        native::hit(already_flashing);
        return true;
    }
    native::hit(full_meter);
    r[A7] = flag;
    gsp_st(c, flag, 0, 1);
    const auto id = gsp_add(c, r[A1], eq::game::FLASH_COMBO_PID, 0);
    GSP_NZ(c, combo.flash);
    c->v = 0;
    if (!create(c, id, combo.flash)) return false;
    GSP_NZ(c, combo.sound);
    c->v = 0;
    return create(c, eq::game::SOUND_PID, combo.sound);
}


bool flash_meter_entry(gsp_t *c, uint32_t player)
{
    auto &r = c->r;
    const auto fighter = r[A0] = read_process_ptr(c, player);
    r[A1] = rd_word(c, fighter + P::PLYR_SIDE);
    get_meter_sprite(c);
    return start_combo_flash(c);
}

bool add_combo_move(gsp_t *c, uint32_t fighter, uint32_t move_bit)
{
    auto &r = c->r;
    native::hit(counted);
    const auto history = fighter + P::COMBO_START;
    r[A1] = rd_word(c, history);
    r[A3] = 1; // Each move adds one even when this wrestler has already used it.
    if (!(r[A1] & move_bit)) {
        native::hit(first_move);
        r[A1] |= move_bit;
        gsp_st(c, history, 0, r[A1]);
    }

    auto owner = fighter;
    r[A14] = rd_word(c, life.rumble);
    if (r[A14]) {
        r[A14] = rd_word(c, owner + eq::plyr::PLYRNUM);
        if (static_cast<int32_t>(r[A14]) <= 1) {
            native::hit(shared_gain);
            r[A1] = 0;
            owner = r[A0] = read_process_ptr(c, 0);
        }
    }
    r[A1] = rd_word(c, owner + eq::plyr::PLYR_SIDE);
    r[A11] = rd_word(c, owner + eq::plyr::PLYRNUM);
    get_meter_sprite(c);
    r[A5] = life.table + r[A11] * L::PLT_SIZE;
    r[A2] = rd_word(c, r[A5] + L::PLT_COMBO_SIZE) + 1;
    gsp_st(c, r[A5] + L::PLT_COMBO_SIZE, 0, r[A2]);
    r[A6] = rd_word(c, life.instant) ? 0u : 16u;
    gsp_sub(c, r[A2], r[A6], 0);
    if (c->n == c->v) return start_combo_flash(c);

    r[A2] = gsp_add(c, combo.images, r[A2] << 5, 0);
    r[A0] = gsp_ld(c, r[A2], 1);
    GSP_NZ(c, r[A0]);
    c->v = 0;
    gsp_st(c, r[A8] + eq::display::ODOFF, 1, gsp_ld(c, r[A0] + eq::sys::IANIOFF, 1));
    gsp_st(c, r[A8] + eq::display::OSAG, 1, gsp_ld(c, r[A0] + eq::sys::ISAG, 1));
    return true;
}

} // namespace

bool flash_player_meter(gsp_t *c, uint32_t, uint32_t player, uint32_t)
{
    return call_cpp<flash_meter_entry>(c, {}, 1, player);
}

bool add_animation_combo(gsp_t *c, const AnimationCombo &effect)
{
    auto &r = c->r;
    r[A4] = effect.pc;
    r[A10] = effect.track;
    r[A13] = effect.fighter;
    const auto saved_a8 = r[A8];
    const Frame saved_victim(c), saved_pc(c), saved_meter(c), saved_track(c);
    const bool ok = call_cpp<add_combo_move>(c, {}, effect.caller_slots + 1, effect.fighter, effect.move);
    r[A0] = effect.victim;
    r[A4] = effect.pc;
    r[A8] = saved_a8;
    r[A10] = effect.track;
    return ok;
}

bool register_combo_counter(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_counter(s);
    const auto count = s("ADD_TO_COMBO_COUNT"), flash = s("SET_FLASHING");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(count, [](gsp_t *c) { return add_combo_move(c, c->r[A13], c->r[A7]) ? returns(c) : 1; }, "ADD_TO_COMBO_COUNT") ||
        !gsp_native_register_entry(flash, [](gsp_t *c) { return flash_meter_entry(c, c->r[A10]) ? returns(c) : 1; }, "SET_FLASHING")) {
        error = "cannot register combo meter growth and flashing";
        return false;
    }
    return true;
}

uint32_t live_teams(gsp_t *c)
{
    uint32_t bits = 0;
    for (unsigned i = 0; i < eq::game::NUM_WRES; ++i) {
        const auto player = rd_long(c,life.roster + c->fs[1]*i);
        if (!player) continue;
        auto &last = c->r[A14];
        last = rd_word(c,player + eq::plyr::PLYRMODE);
        if (!gsp_sub(c,last,eq::plyr::MODE_DEAD,0)) {
            last = rd_word(c,player + eq::plyr::STATUS_FLAGS);
            if (!(last & eq::plyr::M_ZOMBIE)) continue;
            native::hit(zombie);
        }
        last = rd_word(c,player + eq::plyr::PLYR_SIDE);
        bits |= last ? 2u : 1u;
    }
    c->r[A0] = bits;
    set_result_flags(c,bits);
    return bits;
}

namespace {
// ---- set_winner ----

// #a2wins: the winner's side's round count (two in the final match and the rumble); match_winner at two; a3 his
// PLYRNUM.
bool award_round(gsp_t *c, uint32_t winner)
{
    auto &r = c->r;
    const bool right = word(c, winner + P::PLYR_SIDE) != 0;
    const auto counter = r[A0] = right ? round.right_rounds : round.left_rounds;
    const auto winner_bit = r[A1] = right ? 2u : 1u;
    auto rounds = word(c, counter) + 2;
    if (eight_on_one(c)) native::hit(final);
    else if (!(r[A14] = word(c, round.rumble))) --rounds;
    wr_word(c, counter, rounds);
    r[A4] = rounds;
    if (!gsp_sub(c, rounds, 2, 0)) {
        native::hit(match_won);
        wr_word(c, round.match_winner, winner_bit);
    }
    set_result_flags(c, r[A3] = word(c, winner + P::PLYRNUM));
    return true;
}

// The first active wrestler (#bogus); none: a2 = -1 (N).
bool any_winner(gsp_t *c)
{
    auto &r = c->r;
    native::hit(bogus);
    r[A1] = round.roster;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        r[A2] = rd_long(c, r[A1]);
        r[A1] += 32;
        if (!zero(c, r[A2])) return award_round(c, r[A2]);
    }
    set_result_flags(c, r[A2] = 0xFFFFFFFFu);
    return true;
}

// set_winner: a3 the PLYRNUM of a winner (the pinner if any); N (a2 = -1): nobody landed a hit, game over.
bool set_winner(gsp_t *c)
{
    auto &r = c->r;
    if (!zero(c, r[A14] = rd_long(c, round.time))) {
        r[A1] = round.roster;
        r[A3] = 0;
        for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
            r[A2] = rd_long(c, r[A1]);
            r[A1] += 32;
            if (zero(c, r[A2])) continue;
            r[A14] = word(c, r[A2] + P::PLYRMODE);
            if (!gsp_sub(c, r[A14], P::MODE_DEAD, 0)) continue;
            r[A14] = word(c, r[A2] + P::STATUS_FLAGS);
            if ((r[A14] >> P::B_DID_PIN) & 1) {
                native::hit(live_pin);
                return award_round(c, r[A2]);
            }
            r[A3] = r[A2];
        }
        if (!zero(c, r[A2] = r[A3])) {
            native::hit(live);
            return award_round(c, r[A2]);
        }
        return any_winner(c);
    }
    native::hit(timeout);
    r[A2] = rd_long(c, round.roster + 0x40);
    if (eight_on_one(c) || !zero(c, r[A14] = word(c, round.rumble))) {
        native::hit(drones);
        return award_round(c, r[A2]);
    }
    struct TeamHealth {
        uint32_t count = 0;
        uint32_t total = 0;
    } left_team, right_team;
    r[A8] = round.roster;
    for (r[A9] = G::NUM_WRES; r[A9]; --r[A9]) {
        const auto fighter = r[A10] = rd_long(c, r[A8]);
        r[A8] += 32;
        if (!fighter) continue;
        const auto health = read_player_health(c, word(c, fighter + P::PLYRNUM));
        const auto side = r[A14] = word(c, fighter + P::PLYR_SIDE);
        auto &team = side ? right_team : left_team;
        ++team.count;
        team.total += health;
    }
    const auto left = r[A5] = unsigned_quotient(left_team.total, left_team.count).value;
    const auto right = r[A7] = unsigned_quotient(right_team.total, right_team.count).value;
    r[A4] = left_team.count;
    r[A6] = right_team.count;
    gsp_sub(c, right, left, 0);
    uint32_t side;
    if (static_cast<int32_t>(left) > static_cast<int32_t>(right)) {
        native::hit(team1);
        side = 0;
    } else if (left != right) {
        native::hit(team2);
        side = 1;
    } else {
        native::hit(tie);
        r[A8] = round.roster;
        uint32_t latest_hit = 0, latest_side = 0;
        for (r[A9] = G::NUM_WRES; r[A9]; --r[A9]) {
            r[A10] = rd_long(c, r[A8]);
            r[A8] += 32;
            if (zero(c, r[A10])) continue;
            r[A14] = rd_long(c, r[A10] + P::LAST_HIT_TIME);
            gsp_sub(c, r[A14], latest_hit, 0);
            if (static_cast<int32_t>(r[A14]) <= static_cast<int32_t>(latest_hit)) continue;
            latest_hit = r[A14];
            latest_side = word(c, r[A10] + P::PLYR_SIDE);
        }
        r[A0] = latest_hit;
        r[A1] = latest_side;
        if (zero(c, latest_hit)) {
            set_result_flags(c, r[A2] = 0xFFFFFFFFu);
            return true;
        }
        side = !zero(c, latest_side);
    }
    r[A4] = side;
    r[A1] = round.roster;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        r[A2] = rd_long(c, r[A1]);
        r[A1] += 32;
        if (zero(c, r[A2])) continue;
        r[A14] = word(c, r[A2] + P::PLYRMODE);
        if (!gsp_sub(c, r[A14], P::MODE_DEAD, 0)) continue;
        r[A14] = word(c, r[A2] + P::PLYR_SIDE);
        if (gsp_sub(c, r[A4], r[A14], 0)) continue;
        r[A3] = word(c, r[A2] + P::PLYRNUM);
        return award_round(c, r[A2]);
    }
    return any_winner(c);
}

} // namespace

std::optional<uint32_t> decide_round(gsp_t *c)
{
    const Frame frame(c);
    set_winner(c);
    if (c->n) return std::nullopt;
    return c->r[A3];
}

bool register_round_result(const Symbols &s)
{
    const auto entry = s("set_winner");
    if (s.error.empty() && gsp_native_register_entry(entry, [](gsp_t *c) {
            return set_winner(c) && !c->stop ? returns(c) : 1;
        }, "end of round")) return true;
    if (s.error.empty()) s.error = "cannot register the round winner";
    return false;
}

bool register_live_roster(const Symbols &s)
{
    const auto entry = s("get_live_bits");
    if (s.error.empty() && gsp_native_register_entry(entry, [](gsp_t *c) {
            live_teams(c);
            return returns(c);
        }, "get_live_bits")) return true;
    if (s.error.empty()) s.error = "cannot register the live roster";
    return false;
}

} // namespace wwf::game
