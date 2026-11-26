// AWARD.ASM: slide the selected player's powerup bars onto the screen.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t objects, sleeper, wake, after_return; } bars;
constexpr uint32_t left_id = eq::game::TYPVELALWAYS + 0x10, right_id = left_id + 1;
constexpr uint32_t travel = 125, speed = 25; // PU_LEND_X, PU_BAR_VELOCITY
native::Probe slide("move_pu_bars_on: a tick"), moved("move_pu_bars_on: matched object"),
              finished("move_pu_bars_on: returned");

int move_bars(gsp_t *c)
{
    native::hit(slide);
    auto slot = rd_long(c, bars.objects);
    while (slot) {
        c->r[A1] = rd_word(c, slot + eq::display::OID);
        if (!gsp_sub(c, c->r[A1], c->r[A9], 0)) {
            native::hit(moved);
            const auto position = slot + eq::display::OXPOS;
            c->r[A1] = gsp_add(c, rd_word(c, position), c->r[A10], 0);
            wr_word(c, position, c->r[A1]);
        }
        slot = rd_long(c, slot);
    }
    c->r[A14] = 0;
    GSP_NZ(c, 0);
    c->v = 0;
    return sleep(c, bars.sleeper, 1, bars.wake);
}

int start_bars(gsp_t *c)
{
    // PUSHP: these four locals survive all five sleeps of the JSRP call.
    for (auto reg : {A8, A9, A10, A11}) {
        c->r[A12] -= 32;
        wr_long(c, c->r[A12], c->r[reg]);
    }
    c->r[A11] = travel;
    const bool right = c->r[A8] != 0;
    c->r[A9] = right ? right_id : left_id;
    c->r[A10] = right ? gsp_sub(c, 0, speed, 0) : speed;
    return move_bars(c);
}

int resume_bars(gsp_t *c)
{
    c->r[A11] = gsp_sub(c, c->r[A11], speed, 0);
    if (c->r[A11]) return move_bars(c);
    native::hit(finished);
    for (auto reg : {A11, A10, A9, A8}) {
        c->r[reg] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = bars.after_return; // EXGPC in RETP
    return 1;
}
} // namespace

bool register_award_options(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bars = {s("OBJLST"), s("PRCSLP"), s("AWARD::__blk520.list_end.wake"), s("show_player_options")};
    const auto start = s("move_pu_bars_on");
    if (!error.empty()) return false;
    if (!gsp_native_register(start, 1, start_bars, "move_pu_bars_on") ||
        !gsp_native_register(bars.wake, 1, resume_bars, "move_pu_bars_on: wake")) {
        error = "cannot register powerup bars";
        return false;
    }
    return true;
}
} // namespace wwf::game
