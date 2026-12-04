// SELECT.ASM: manual and random navigation on the four-row, two-column wrestler grid.
#include "game/text_render.h"
#include "game/select_navigation.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t object_id, message, first_layout, second_layout; } grid;
native::Probe edge("select: cursor blocked at grid edge"), homing("select: random cursor seeks its target");
constexpr uint32_t kRandomMoveDelay = 5;
} // namespace

CursorAction move_grid_cursor(uint32_t &slot, uint32_t directions)
{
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

CursorAction step_random_cursor(gsp_t *c, uint32_t &slot, RandomCursorTiming &timing, uint32_t target)
{
    timing.delay = kRandomMoveDelay;
    if (static_cast<int32_t>(--timing.moves) <= 0) {
        native::hit(homing);
        if (target == slot) return CursorAction::confirm;
        if (draw_zero_to(c, 3)) {
            if (target / 2 != slot / 2) return move_grid_cursor(slot, target < slot ? 1 : 2);
            slot ^= 1;
            return CursorAction::move;
        }
    }
    const auto direction = draw_zero_to(c, 2);
    if (direction == 2) {
        if (slot >= 2) return move_grid_cursor(slot, 1);
        if (draw_zero_to(c, 1)) return move_grid_cursor(slot, 2);
    } else if (direction == 1) {
        if (slot < 6) return move_grid_cursor(slot, 2);
        if (draw_zero_to(c, 1)) return move_grid_cursor(slot, 1);
    }
    slot ^= 1;
    return CursorAction::move;
}

RandomSelectionPrompt random_selection_prompt(bool second)
{
    const auto id = eq::game::TYPTEXT | (second ? eq::game::SUBMES2 : eq::game::SUBMES1);
    return {second ? grid.second_layout : grid.first_layout, grid.message, grid.object_id, id};
}

RandomCursorTiming select_random_destination(gsp_t *c, uint32_t process)
{
    wr_word(c, process + kSelectDestination, draw_zero_to(c, 7));
    return {14, kRandomMoveDelay};
}

bool register_select_navigation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_text_render(s);
    grid = {s("mess_objid"), s("__blk260#message_string"),
            s("__blk260#message_setup"), s("__blk260#message_setup2")};
    return error.empty();
}
} // namespace wwf::game
