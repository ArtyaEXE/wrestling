// LIFEBAR.ASM health and combo meter queries.
#include "game/lifebar.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
struct { uint32_t table, rumble, instant, roster, comeback; } life;
native::Probe bucking("anyone_bucking: active buckoff"), denied("anyone_bucking: rumble"),
              protected_roster("set_all_buckoffs"), injured("is_perfect: injured teammate");
native::Probe comeback_denied("arm_comeback_award: injured opponent"), comeback_armed("arm_comeback_award: armed");
native::Probe shared("CHECK_COMBO_GO: royal rumble, player 2 shares player 1's meter"),
              instant("CHECK_COMBO_GO: instant combos");

} // namespace

uint32_t read_player_health(gsp_t *c, uint32_t player)
{
    const auto address = gsp_add(c, player * L::PLT_SIZE, life.table, 0);
    const auto value = rd_word(c, address + L::PLT_LIFE);
    c->r[A0] = value;
    c->r[A1] = c->fe[1] ? gsp_sext(player, c->fs[1]) : gsp_zext(player, c->fs[1]);
    set_result_flags(c, value);
    return value;
}

uint32_t player_health(gsp_t *c, uint32_t player)
{
    return gsp_rd(c, life.table + player * L::PLT_SIZE + L::PLT_LIFE, 16);
}

void get_health(gsp_t *c) { read_player_health(c, c->r[A1]); }

void bind_life_data(const Symbols &s)
{
    life = {s("life_data"), s("royal_rumble"), s("instant_combos_on"), s("process_ptrs"), s("pcomeback")};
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

void check_perfect_match(gsp_t *c, uint32_t fighter)
{
    if (eight_on_one(c)) { c->c = 0; return; }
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
            return;
        }
    }
    c->c = 1;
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

bool combo_available(gsp_t *c, uint32_t fighter)
{
    auto player = rd_word(c, fighter + eq::plyr::PLYRNUM);
    if (rd_word(c, life.rumble) && player == 1) {
        native::hit(shared);
        player = 0;
    }
    const auto meter = c->r[A14] = rd_word(c, life.table + player * L::PLT_SIZE + L::PLT_COMBO_SIZE);
    const auto threshold = c->r[A1] = rd_word(c, life.instant) ? 0u : 16u;
    if (!threshold) native::hit(instant);
    gsp_sub(c, meter, threshold, 0);
    return !(c->n ^ c->v);
}

void check_combo_meter(gsp_t *c) { combo_available(c, c->r[A8]); }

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
struct {
    uint32_t meters, flag, images, flash, sound;
} combo;
native::Probe counted("ADD_TO_COMBO_COUNT"), first_move("ADD_TO_COMBO_COUNT: first time for this move"),
              shared_gain("ADD_TO_COMBO_COUNT: rumble: the first player's meter"),
              full_meter("ADD_TO_COMBO_COUNT: start the flashing"), already_flashing("ADD_TO_COMBO_COUNT: full, flashing already");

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

}

bool flash_player_meter(gsp_t *c, uint32_t player)
{
    auto &r = c->r;
    const auto fighter = r[A0] = read_process_ptr(c, player);
    r[A1] = rd_word(c, fighter + P::PLYR_SIDE);
    get_meter_sprite(c);
    return start_combo_flash(c);
}

void bind_combo_counter(const Symbols &s)
{
    bind_life_data(s);
    bind_process_ptrs(s);
    bind_process_lists(s);
    combo = {s("meter_data"), s("COMBO_FLASH_FLAG"), s("WHICH_SIZE_BAR"), s("FLASH_COMBO"), s("DO_COMBO_SOUND")};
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

bool register_combo_counter(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_counter(s);
    const auto count = s("ADD_TO_COMBO_COUNT"), flash = s("SET_FLASHING");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(count, [](gsp_t *c) { return add_combo_move(c, c->r[A13], c->r[A7]) ? returns(c) : 1; }, "ADD_TO_COMBO_COUNT") ||
        !gsp_native_register_entry(flash, [](gsp_t *c) { return flash_player_meter(c, c->r[A10]) ? returns(c) : 1; }, "SET_FLASHING")) {
        error = "cannot register combo meter growth and flashing";
        return false;
    }
    return true;
}

}
