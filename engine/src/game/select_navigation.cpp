// SELECT.ASM: navigation on the two-column wrestler grid and the CALLA RNDPER selection.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t adjust, wait, confirm, random, setup, print, object_id, message, layout[2];
} grid;
constexpr uint32_t kChoose = 0xff971670u, kApproach = 0xff971740u, kRolled = 0xff971840u;
constexpr uint32_t kTopRoll = 0xff971960u, kBottomRoll = 0xff971a10u;
constexpr uint32_t kSetup = 0xff971fd0u, kPrinted = 0xff9720c0u, kDestination = 0xff972110u;
constexpr uint32_t kTargetField = 0x160, kStepDelay = 5;
native::Probe edge("select: cursor blocked at grid edge"), homing("select: random cursor seeks its target");

int block_move(gsp_t *c)
{
    native::hit(edge);
    return native::continue_original(c, grid.wait);
}

int down(gsp_t *c)
{
    gsp_sub(c, c->r[A11], 6, 0);
    if (!native::is_lt(c)) return block_move(c);
    c->r[A11] = gsp_add(c, c->r[A11], 2, 0);
    return native::continue_original(c, grid.adjust);
}

int up(gsp_t *c)
{
    gsp_sub(c, c->r[A11], 2, 0);
    if (native::is_lt(c)) return block_move(c);
    c->r[A11] = gsp_sub(c, c->r[A11], 2, 0);
    return native::continue_original(c, grid.adjust);
}

template<bool Right>
int horizontal(gsp_t *c)
{
    c->z = !(c->r[A11] & 1);
    if (static_cast<bool>(c->z) != Right) return block_move(c);
    c->r[A11] = Right ? gsp_add(c, c->r[A11], 1, 0) : gsp_sub(c, c->r[A11], 1, 0);
    return native::continue_original(c, grid.adjust);
}

int sideways(gsp_t *c)
{
    c->r[A11] ^= 1;
    c->z = c->r[A11] == 0;
    return native::continue_original(c, grid.adjust);
}

int choose_direction(gsp_t *c)
{
    c->r[A0] = 2;
    return native::call_original(c, grid.random, kRolled);
}

int direction_rolled(gsp_t *c)
{
    if (!gsp_sub(c, c->r[A0], 2, 0)) {
        gsp_sub(c, c->r[A11], 2, 0);
        if (!native::is_lt(c)) return up(c);
        c->r[A0] = native::mov(c, 1);
        return native::call_original(c, grid.random, kTopRoll);
    }
    if (!gsp_sub(c, c->r[A0], 1, 0)) {
        gsp_sub(c, c->r[A11], 5, 0);
        if (native::is_le(c)) return down(c);
        c->r[A0] = native::mov(c, 1);
        return native::call_original(c, grid.random, kBottomRoll);
    }
    return sideways(c);
}

int approach_target(gsp_t *c)
{
    if (!native::mov(c, c->r[A0])) return choose_direction(c);
    const auto target = native::mov_ld(c, c->r[A13] + kTargetField, 0);
    c->r[A14] = gsp_srl(c, target ^ c->r[A11], 1);
    if (c->z) return sideways(c);
    c->r[A14] = target;
    gsp_sub(c, target, c->r[A11], 0);
    return native::is_lt(c) ? up(c) : down(c);
}

int random_step(gsp_t *c)
{
    c->r[A6] = kStepDelay;
    c->r[A7] = gsp_sub(c, c->r[A7], 1, 0);
    if (native::is_p(c)) return choose_direction(c);
    native::hit(homing);
    c->r[A14] = rd_word(c, c->r[A13] + kTargetField);
    if (!gsp_sub(c, c->r[A11], c->r[A14], 0)) return native::continue_original(c, grid.confirm);
    c->r[A0] = 3;
    return native::call_original(c, grid.random, kApproach);
}

int begin_random(gsp_t *c)
{
    c->r[A2] = grid.layout[0];
    if (native::mov(c, c->r[A10])) c->r[A2] = native::mov(c, grid.layout[1]);
    return native::call_original(c, grid.setup, kSetup);
}

int print_message(gsp_t *c)
{
    const auto id = c->r[A10] ? eq::game::SUBMES2 : eq::game::SUBMES1;
    c->r[A0] = eq::game::TYPTEXT | id;
    wr_word(c, grid.object_id, c->r[A0]);
    c->r[A4] = native::mov(c, grid.message);
    return native::call_original(c, grid.print, kPrinted);
}

int set_destination(gsp_t *c)
{
    wr_word(c, c->r[A13] + kTargetField, c->r[A0]);
    c->r[A6] = kStepDelay;
    c->r[A7] = native::mov(c, 14);
    return native::continue_original(c, grid.wait);
}
} // namespace

bool register_select_navigation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    grid = {s("__blk260#adjust"), s("__blk260#waitloop"), s("__blk260#but_hit"), s("RNDRNG0"), s("setup_message"),
            s("print_string_C2"), s("mess_objid"), s("__blk260#message_string"),
            {s("__blk260#message_setup"), s("__blk260#message_setup2")}};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("__blk260#stick_down"), down}, {s("__blk260#stick_up"), up}, {s("__blk260#stick_left"), horizontal<false>},
        {s("__blk260#stick_right"), horizontal<true>}, {kChoose, random_step}, {kApproach, approach_target}, {kRolled, direction_rolled},
        {kTopRoll, [](gsp_t *c){ return native::mov(c, c->r[A0]) ? down(c) : sideways(c); }},
        {kBottomRoll, [](gsp_t *c){ return native::mov(c, c->r[A0]) ? up(c) : sideways(c); }},
        {s("__blk260#begin_random_select"), begin_random}, {kSetup, print_message},
        {kPrinted, [](gsp_t *c){ c->r[A0] = native::mov(c, 7); return native::call_original(c, grid.random, kDestination); }},
        {kDestination, set_destination}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn] : entries) {
        if (!gsp_native_register(addr, 1, fn, "select: grid navigation")) {
            error = "cannot register wrestler grid navigation";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
