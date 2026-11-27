// LIFEBAR.ASM health and combo meter queries.
#include "game/lifebar.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
struct { uint32_t table, rumble, instant; } life;
native::Probe shared("CHECK_COMBO_GO: royal rumble, player 2 shares player 1's meter"),
              instant("CHECK_COMBO_GO: instant combos");

void get_health(gsp_t *c)
{
    c->r[SP] -= c->fs[1];
    gsp_st(c, c->r[SP], 1, c->r[A1]);
    const auto address = gsp_add(c, c->r[A1] * L::PLT_SIZE, life.table, 0);
    c->r[A0] = rd_word(c, address + L::PLT_LIFE);
    c->r[A1] = gsp_ld(c, c->r[SP], 1);
    c->r[SP] += c->fs[1];
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
}
}

void bind_life_data(const Symbols &s)
{
    life = {s("life_data"), s("royal_rumble"), s("instant_combos_on")};
}

void check_combo_meter(gsp_t *c)
{
    auto player = rd_word(c, c->r[A8] + eq::plyr::PLYRNUM);
    if (rd_word(c, life.rumble) && player == 1) {
        native::hit(shared);
        player = 0;
    }
    c->r[A14] = rd_word(c, life.table + player * L::PLT_SIZE + L::PLT_COMBO_SIZE);
    c->r[A1] = rd_word(c, life.instant) ? 0u : 16u;
    if (!c->r[A1]) native::hit(instant);
    gsp_sub(c, c->r[A14], c->r[A1], 0);
}

bool register_life_data(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_life_data(s);
    const auto health = s("get_health"), combo = s("CHECK_COMBO_GO");
    if (!error.empty()) return false;
    if (!gsp_native_register(health, 1, [](gsp_t *c) { get_health(c); return returns(c); }, "get_health") ||
        !gsp_native_register(combo, 1, [](gsp_t *c) { check_combo_meter(c); return returns(c); }, "CHECK_COMBO_GO")) {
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

bool flash_player_meter(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = r[A10];
    { Frame frame(c); get_process_ptr(c); }
    r[A1] = rd_word(c, r[A0] + eq::plyr::PLYR_SIDE);
    get_meter_sprite(c);
    return start_combo_flash(c);
}
}

void bind_combo_counter(const Symbols &s)
{
    bind_life_data(s);
    bind_process_ptrs(s);
    bind_process_lists(s);
    combo = {s("meter_data"), s("COMBO_FLASH_FLAG"), s("WHICH_SIZE_BAR"), s("FLASH_COMBO"), s("DO_COMBO_SOUND")};
}

bool add_combo_move(gsp_t *c)
{
    auto &r = c->r;
    native::hit(counted);
    const auto history = r[A13] + eq::plyr::COMBO_START;
    r[A1] = rd_word(c, history);
    r[A3] = 1; // Each move adds one even when this wrestler has already used it.
    if (!(r[A1] & r[A7])) {
        native::hit(first_move);
        r[A1] |= r[A7];
        gsp_st(c, history, 0, r[A1]);
    }

    auto owner = r[A13];
    r[A14] = rd_word(c, life.rumble);
    if (r[A14]) {
        r[A14] = rd_word(c, owner + eq::plyr::PLYRNUM);
        if (static_cast<int32_t>(r[A14]) <= 1) {
            native::hit(shared_gain);
            r[A1] = 0;
            { Frame frame(c); get_process_ptr(c); }
            owner = r[A0];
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
    if (!gsp_native_register(count, 1, [](gsp_t *c) { return add_combo_move(c) ? returns(c) : 1; }, "ADD_TO_COMBO_COUNT") ||
        !gsp_native_register(flash, 1, [](gsp_t *c) { return flash_player_meter(c) ? returns(c) : 1; }, "SET_FLASHING")) {
        error = "cannot register combo meter growth and flashing";
        return false;
    }
    return true;
}

}
