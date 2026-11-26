// SCREEN.ASM: open or close the screen by starting one MOVE_LINE process per bar.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t state, speed, direction, first, start, top, bottom, which_screen, which_pal;
    uint32_t palette, get_palette, clean_palette, buttons, sound, create, sleep, move, lines, init, idle;
    uint32_t top_wake, bottom_wake, finish_wake;
} screen;

constexpr uint32_t kFullWidth = 400u << 16, kBottomEdge = 254u << 16;
using native::hit;
using native::Probe;
Probe opened("OPEN_SCREEN_LINE"), closed("CLOSE_SCREEN_LINE"), bar("DO_LINES: a bar"),
    fast("CLOSE_SCREEN_LINE: half duration"), normal("CLOSE_SCREEN_LINE: full duration"),
    down("DO_LINES: top down"), up("DO_LINES: bottom up"), sounded("DO_LINES: line sound"),
    delayed("DO_LINES: sleep between bars"), immediate("DO_LINES: no delay"), cleaned("OPEN_SCREEN_LINE: palettes cleaned");

void initial_lines(gsp_t *c)
{
    auto at = screen.first;
    for (unsigned pair = 0; pair < 4; ++pair) {
        for (const auto value : {c->r[A3], c->r[A0], c->r[A1], c->r[A0]}) {
            wr_long(c, at, value);
            at += 32;
        }
    }
    c->r[A2] = at;
    c->r[A1] = screen.lines;
    GSP_NZ(c, screen.lines);
    c->v = 0;
    wr_long(c, screen.which_screen, screen.lines);
}

int finish_transition(gsp_t *c)
{
    wr_long(c, screen.which_screen, screen.idle);
    wr_long(c, screen.top, 0);
    wr_long(c, screen.bottom, 0);
    c->r[A1] = rd_long(c, screen.start);
    if (gsp_sub(c, c->r[A1], screen.first, 0)) {
        hit(cleaned);
        if (!call(c, screen.clean_palette)) return 1; // TODO(pal): call -> C++
    }
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = screen.init; // The label following RETP.
    return 1;
}

template<bool TopDown> int emit_bars(gsp_t *c)
{
    while (c->r[A10] != (TopDown ? 7u : 0u)) {
        hit(bar);
        if (rd_word(c, screen.state) != eq::game::INAMODE) {
            hit(sounded);
            if (!call(c, screen.sound, {{A0, 18}})) return 1;
        }
        if (!create(c, screen.create, 0, screen.move)) return 1;
        if (c->r[A9]) {
            hit(delayed);
            return sleep(c, screen.sleep, c->r[A9], TopDown ? screen.top_wake : screen.bottom_wake);
        }
        hit(immediate);
        c->r[A10] += TopDown ? 1u : -1u;
    }
    return sleep(c, screen.sleep, c->r[A8] - c->r[A9] + 2, screen.finish_wake);
}

template<bool TopDown> int next_bar(gsp_t *c)
{
    c->r[A10] += TopDown ? 1u : -1u;
    return emit_bars<TopDown>(c);
}

template<bool Opening> int start_transition(gsp_t *c)
{
    auto &r = c->r;
    if constexpr (Opening) {
        hit(opened);
        r[A8] = rd_word(c, screen.speed);
    } else {
        hit(closed);
        bool halve = rd_word(c, screen.state) == eq::game::INAMODE;
        if (!halve) {
            if (!call(c, screen.buttons)) return 1;
            halve = !c->z;
        }
        if (halve) {
            hit(fast);
            r[A8] >>= 1;
        } else hit(normal);
        wr_word(c, screen.speed, r[A8]);
    }
    if (!call(c, screen.get_palette, {{A0, screen.palette}})) return 1; // TODO(pal): call -> C++
    wr_word(c, screen.which_pal, r[A0]);
    wr_long(c, screen.start, screen.first + (Opening ? 64u : 0u));
    r[A3] = 0;
    r[A0] = Opening ? kFullWidth : 0;
    r[A1] = Opening ? 0 : kFullWidth;
    initial_lines(c);
    r[A11] = kFullWidth;
    gsp_divs(c, A8, A11);
    const bool top_down = static_cast<int32_t>(r[A9]) < 0;
    if constexpr (Opening) {
        r[A11] = 0u - r[A11];
        wr_long(c, top_down ? screen.bottom : screen.top, top_down ? 0u - kBottomEdge : kBottomEdge);
    }
    wr_word(c, screen.direction, r[A9]);
    if (top_down) {
        hit(down);
        r[A9] = 0u - r[A9];
        r[A10] = 1;
        return emit_bars<true>(c);
    }
    hit(up);
    r[A10] = 6;
    return emit_bars<false>(c);
}

native::Probe shuffled("RANDOMIZE_TABLES: a swap");
int shuffle_table(gsp_t *c)
{
    const auto table = c->r[A3];
    for (c->r[A2] = 1279; c->r[A2]; --c->r[A2]) {
        c->r[A0] = c->r[A2];
        { const Frame frame(c); rndrng0(c); }
        native::hit(shuffled);
        c->r[A0] = table + 32u * c->r[A0];
        c->r[A4] = gsp_add(c, 32u * c->r[A2], table, 0);
        c->r[A14] = rd_long(c, c->r[A0]);
        wr_long(c, c->r[A0], rd_long(c, c->r[A4]));
        wr_long(c, c->r[A4], c->r[A14]);
        GSP_NZ(c, c->r[A14]);
        c->v = 0;
    }
    return returns(c);
}

}  // namespace

bool register_screen_transition(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    screen = {s("GAMSTATE"), s("WHAT_SPEED"), s("WHICH_WAY"), s("LINE_1"), s("LINE_START"), s("TOP_LEFT"),
              s("BOT_RIGHT"), s("WHICH_SCREEN"), s("which_pal"), s("HORZTRN1P"), s("pal_getf"), s("pal_clean"),
              s("get_all_buttons_cur2"), s("triple_sound"), s("GETPRC"), s("PRCSLP"), s("MOVE_LINE"),
              s("LINES"), s("SET_INITIAL_LINES"), s("DUMRETS"), s("SCREEN::NO_SOUNDS.wake"), s("SCREEN::NO_SOUNDS2.wake"), s("SCREEN::EXIT_CLOSE_LINE.wake")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("RANDOMIZE_TABLES"), shuffle_table, "RANDOMIZE_TABLES"}, {s("OPEN_SCREEN_LINE"), start_transition<true>, "OPEN_SCREEN_LINE"},
        {s("CLOSE_SCREEN_LINE"), start_transition<false>, "CLOSE_SCREEN_LINE"},
        {screen.init, [](gsp_t *c){ initial_lines(c); return returns(c); }, "SET_INITIAL_LINES"},
        {screen.top_wake, next_bar<true>, "DO_LINES: next top down"}, {screen.bottom_wake, next_bar<false>, "DO_LINES: next bottom up"},
        {screen.finish_wake, finish_transition, "EXIT_CLOSE_LINE: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game
