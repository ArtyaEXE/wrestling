// SELECT.ASM: manual and random navigation on the four-row, two-column wrestler grid.
#include "game/text_render.h"
#include "game/select_navigation.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t object_id, message, layout[2]; } grid;
native::Probe edge("select: cursor blocked at grid edge"), homing("select: random cursor seeks its target");

uint32_t roll(gsp_t *c, uint32_t maximum)
{
    c->r[A0] = maximum;
    const Frame frame(c);  // RNDRNG0 mixes the original stack depth into RAND.
    rndrng0(c);
    return c->r[A0];
}
} // namespace

CursorAction move_grid_cursor(gsp_t *c, uint32_t directions)
{
    auto &slot = c->r[A11];
    if (directions & 2) {
        if (slot < 6) { slot += 2; return CursorAction::move; }
    } else if (directions & 1) {
        if (slot >= 2) { slot -= 2; return CursorAction::move; }
    } else if (directions & 4) {
        if (slot & 1) { --slot; return CursorAction::move; }
    } else if (directions & 8) {
        if (!(slot & 1)) { ++slot; return CursorAction::move; }
    } else {
        return CursorAction::wait;
    }
    native::hit(edge);
    return CursorAction::wait;
}

CursorAction step_random_cursor(gsp_t *c)
{
    auto &slot = c->r[A11];
    c->r[A6] = 5;
    if (static_cast<int32_t>(--c->r[A7]) <= 0) {
        native::hit(homing);
        const auto target = rd_word(c, c->r[A13] + kSelectDestination);
        if (target == slot) return CursorAction::confirm;
        if (roll(c, 3)) {
            if (target / 2 != slot / 2) return move_grid_cursor(c, target < slot ? 1 : 2);
            slot ^= 1;
            return CursorAction::move;
        }
    }
    const auto direction = roll(c, 2);
    if (direction == 2) {
        if (slot >= 2) return move_grid_cursor(c, 1);
        if (roll(c, 1)) return move_grid_cursor(c, 2);
    } else if (direction == 1) {
        if (slot < 6) return move_grid_cursor(c, 2);
        if (roll(c, 1)) return move_grid_cursor(c, 1);
    }
    slot ^= 1;
    return CursorAction::move;
}

bool begin_random_selection(gsp_t *c)
{
    const bool second = c->r[A10] != 0;
    if (!call_cpp<setup_message>(c, {{A2, grid.layout[second]}})) return false;
    const auto id = eq::game::TYPTEXT | (second ? eq::game::SUBMES2 : eq::game::SUBMES1);
    wr_word(c, grid.object_id, id);
    if (!call_cpp<print_centered_text>(c, {{A0, id}, {A4, grid.message}})) return false;
    wr_word(c, c->r[A13] + kSelectDestination, roll(c, 7));
    c->r[A6] = 5;
    c->r[A7] = 14;
    return true;
}

bool register_select_navigation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_text_render(s);
    grid = {s("mess_objid"), s("__blk260#message_string"),
            {s("__blk260#message_setup"), s("__blk260#message_setup2")}};
    return error.empty();
}
} // namespace wwf::game
