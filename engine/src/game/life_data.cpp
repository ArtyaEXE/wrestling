// LIFEBAR.ASM health and combo meter queries.
#include "game/lifebar.h"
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
}
