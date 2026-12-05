// SCREEN.ASM moving bars share the LINE_1 table with the display callback.
#include "game/screen_bars.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t first, direction, top_left, bottom_right, sleeper, die, horizontal_wake, vertical_wake;
} bars;

struct Bar {
    uint32_t remaining, position, index, step;
    bool opening() const { return static_cast<int32_t>(step) < 0; }
    ProcessLocals locals() const { return {remaining, position, index, step}; }
};

native::Probe moving_bar("MOVE_LINE: a bar"), moving_edge("MOVE_LINE: start edge"), solid_bar("MOVE_LINE: the bar solid"),
              cleared_bar("MOVE_LINE: cleared width"), expand_tick("EXPAND_LINE: a tick"), move_x("EXPAND_LINE: move X"),
              vmove("MOVE_LINE_VERT"), vmove_top("MOVE_LINE_VERT: top left"), vmove_moves("MOVE_LINE_VERT: position moves"),
              vmove_closed("MOVE_LINE_VERT: closed"), vmove_opened("MOVE_LINE_VERT: opened");

void set_horizontal_edge(gsp_t *c, uint32_t index, bool starting)
{
    const bool upward = (read_raw(c, bars.direction, 16) & 0x8000u) != 0;
    const auto edge = 43 * (index - (starting ? 1u : 0u) + (upward ? 1u : 0u));
    if (starting == upward) wr_long(c, bars.bottom_right, (edge - 254u) << 16);
    else wr_long(c, bars.top_left, edge << 16);
}

void start_bar(gsp_t *c, Bar &bar, bool vertical)
{
    if (vertical) {
        native::hit(vmove);
        if (bar.opening()) {
            native::hit(vmove_top);
            wr_word(c, bars.top_left, bar.index * 50);
        }
    } else {
        native::hit(moving_bar);
        if (bar.opening()) {
            native::hit(moving_edge);
            set_horizontal_edge(c, bar.index, true);
        } else --bar.index;
    }
    bar.position = bars.first + bar.index * 64;
}

void advance_bar(gsp_t *c, const Bar &bar, bool vertical)
{
    if (!vertical) native::hit(expand_tick);
    if (bar.index & 1) {
        native::hit(vertical ? vmove_moves : move_x);
        wr_long(c, bar.position, rd_long(c, bar.position) - bar.step);
    }
    const auto span = bar.position + 32;
    wr_long(c, span, rd_long(c, span) + bar.step);
}

void finish_bar(gsp_t *c, const Bar &bar, bool vertical)
{
    const auto span = bar.position + 32;
    if (bar.opening()) {
        native::hit(vertical ? vmove_opened : cleared_bar);
        wr_long(c, span, 0);
        if (vertical) wr_long(c, bar.position, 256u << 16);
    } else {
        native::hit(vertical ? vmove_closed : solid_bar);
        if (vertical) {
            wr_long(c, span, 256u << 16);
            wr_long(c, bar.position, 0);
            wr_word(c, bars.bottom_right, 0u - (9u - bar.index) * 50);
        } else {
            wr_long(c, bar.position, 0);
            wr_long(c, span, 400u << 16);
            set_horizontal_edge(c, bar.index, false);
        }
    }
}

template<bool Vertical, bool Starting> int move_bar(gsp_t *c)
{
    const auto saved = resume_process_locals(c).locals;
    Bar bar{saved.a8, saved.a9, saved.a10, saved.a11};
    if constexpr (Starting) start_bar(c, bar, Vertical);
    else if (!--bar.remaining) {
        finish_bar(c, bar, Vertical);
        publish_process_locals(c, bar.locals());
        return die(c, bars.die);
    }
    advance_bar(c, bar, Vertical);
    return sleep_task(c, bars.sleeper, 1, Vertical ? bars.vertical_wake : bars.horizontal_wake, bar.locals());
}
}

bool register_screen_bars(const Symbols &s)
{
    bars = {s("LINE_1"), s("WHICH_WAY"), s("TOP_LEFT"), s("BOT_RIGHT"), s("PRCSLP"), s("SUCIDE"),
            s("SCREEN::NO_MOVE_LINE_X.wake"), s("SCREEN::YOU_STAY_HERE.wake")};
    const auto horizontal = s("MOVE_LINE"), vertical = s("MOVE_LINE_VERT");
    if (!s.error.empty()) return false;
    if (register_native_entry(horizontal, move_bar<false, true>, "MOVE_LINE") &&
        register_native_entry(bars.horizontal_wake, move_bar<false, false>, "EXPAND_LINE: wake") &&
        register_native_entry(vertical, move_bar<true, true>, "MOVE_LINE_VERT") &&
        register_native_entry(bars.vertical_wake, move_bar<true, false>, "MOVE_LINE_VERT: wake")) return true;
    s.error = "cannot register screen bar tasks";
    return false;
}
}
