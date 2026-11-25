// SCREEN.ASM: open or close the screen by starting one MOVE_LINE process per bar.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t state, speed, direction, first, start, top, bottom, which_screen, which_pal;
    uint32_t palette, get_palette, clean_palette, buttons, sound, create, sleep, move, lines, init, idle;
    uint32_t top_sound, bottom_sound, top_wake, bottom_wake, done;
} screen;

// Return addresses without labels in SCREEN.ASM. The processes sleep with these addresses on their stacks.
constexpr uint32_t kOpenPalette = 0xff9a7e40u, kOpenInit = 0xff9a7f40u, kCloseButtons = 0xff9a8130u,
                   kClosePalette = 0xff9a81e0u, kCloseInit = 0xff9a82e0u, kTopCreated = 0xff9a84a0u,
                   kBottomCreated = 0xff9a8660u, kFinishWake = 0xff9a8720u;
constexpr uint32_t kFullWidth = 400u << 16, kBottomEdge = 254u << 16;
using native::hit;
using native::Probe;
Probe opened("OPEN_SCREEN_LINE"), closed("CLOSE_SCREEN_LINE"), bar("DO_LINES: a bar"),
    fast("CLOSE_SCREEN_LINE: half duration"), normal("CLOSE_SCREEN_LINE: full duration"),
    down("DO_LINES: top down"), up("DO_LINES: bottom up"), sounded("DO_LINES: line sound"),
    delayed("DO_LINES: sleep between bars"), immediate("DO_LINES: no delay"), cleaned("OPEN_SCREEN_LINE: palettes cleaned");

int initial_lines(gsp_t *c)
{
    auto &r = c->r;
    r[A2] = screen.first;
    // Eight position/width pairs provide six visible bars at either table offset.
    for (int pair = 0; pair < 4; ++pair) {
        for (int field : {A3, A0, A1, A0}) {
            gsp_st(c, r[A2], 1, r[field]);
            r[A2] += c->fs[1];
        }
    }
    r[A1] = native::mov(c, screen.lines);
    gsp_st(c, screen.which_screen, 1, r[A1]);
    return returns(c);
}

int return_to_transition_caller(gsp_t *c)
{
    // RETP uses the process stack at A12 and leaves the address following EXGPC in A7.
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = screen.init;
    return 1;
}

int finish_transition(gsp_t *c)
{
    gsp_st(c, screen.which_screen, 1, screen.idle);
    gsp_st(c, screen.top, 1, 0);
    gsp_st(c, screen.bottom, 1, 0);
    c->r[A1] = gsp_ld(c, screen.start, 1);
    if (gsp_sub(c, c->r[A1], screen.first, 0)) {
        hit(cleaned);
        return native::call_original(c, screen.clean_palette, screen.done);
    }
    return return_to_transition_caller(c);
}

template <bool TopDown>
int create_bar(gsp_t *c)
{
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, screen.move);
    return native::call_original(c, screen.create, TopDown ? kTopCreated : kBottomCreated);
}

template <bool TopDown>
int start_bar(gsp_t *c)
{
    hit(bar);
    c->r[A0] = rd_word(c, screen.state);
    if (gsp_sub(c, c->r[A0], eq::game::INAMODE, 0)) {
        hit(sounded);
        c->r[A0] = 18;
        return native::call_original(c, screen.sound, TopDown ? screen.top_sound : screen.bottom_sound);
    }
    return create_bar<TopDown>(c);
}

template <bool TopDown>
int next_bar(gsp_t *c)
{
    const bool more = TopDown ? ++c->r[A10] != 7 : --c->r[A10] != 0;
    if (more) return start_bar<TopDown>(c);
    const uint32_t remaining = gsp_add(c, c->r[A8] - c->r[A9], 2, 0);
    return sleep(c, screen.sleep, remaining, kFinishWake);
}

template <bool TopDown>
int bar_created(gsp_t *c)
{
    const uint32_t delay = native::mov(c, c->r[A9]);
    c->r[A0] = delay;
    if (!delay) {
        hit(immediate);
        return next_bar<TopDown>(c);
    }
    hit(delayed);
    return sleep(c, screen.sleep, delay, TopDown ? screen.top_wake : screen.bottom_wake);
}

template <bool Opening>
int start_transition(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = kFullWidth;
    gsp_divs(c, A8, A11);
    const bool top_down = static_cast<int32_t>(r[A9]) < 0;
    if (Opening) {
        r[A11] = 0u - r[A11];
        r[A10] = top_down ? 0u - kBottomEdge : kBottomEdge;
        gsp_st(c, top_down ? screen.bottom : screen.top, 1, r[A10]);
    }
    gsp_st(c, screen.direction, 0, r[A9]);
    if (top_down) {
        hit(down);
        r[A9] = 0u - r[A9];
        r[A10] = 1;
        return start_bar<true>(c);
    }
    hit(up);
    r[A10] = 6;
    return start_bar<false>(c);
}

template <bool Opening>
int palette_ready(gsp_t *c)
{
    auto &r = c->r;
    gsp_st(c, screen.which_pal, 0, r[A0]);
    gsp_st(c, screen.start, 1, screen.first + (Opening ? 64u : 0u));
    r[A3] = 0;
    r[A0] = Opening ? kFullWidth : 0;
    r[A1] = Opening ? 0 : kFullWidth;
    native::mov(c, kFullWidth);
    return native::call_original(c, screen.init, Opening ? kOpenInit : kCloseInit);
}

int open_lines(gsp_t *c)
{
    hit(opened);
    c->r[A8] = rd_word(c, screen.speed);
    c->r[A0] = native::mov(c, screen.palette);
    return native::call_original(c, screen.get_palette, kOpenPalette);
}

int closing_speed(gsp_t *c, bool halve)
{
    if (halve) {
        hit(fast);
        c->r[A8] = gsp_srl(c, c->r[A8], 1);
    } else {
        hit(normal);
    }
    gsp_st(c, screen.speed, 0, c->r[A8]);
    c->r[A0] = native::mov(c, screen.palette);
    return native::call_original(c, screen.get_palette, kClosePalette);
}

int close_after_buttons(gsp_t *c) { return closing_speed(c, !c->z); }

int close_lines(gsp_t *c)
{
    hit(closed);
    c->r[A14] = rd_word(c, screen.state);
    if (gsp_sub(c, c->r[A14], eq::game::INAMODE, 0))
        return native::call_original(c, screen.buttons, kCloseButtons);
    return closing_speed(c, true);
}

constexpr uint32_t kShuffledIndex = 0xff9a68b0u, kShuffleDone = 0xff9a6940u;
native::Probe shuffled("RANDOMIZE_TABLES: a swap");
uint32_t random_index;

int choose_swap(gsp_t *c)
{
    c->r[A0] = native::mov(c, c->r[A2]);
    return native::call_original(c, random_index, kShuffledIndex);
}

int shuffle_table(gsp_t *c)
{
    c->r[A2] = 1279;
    return choose_swap(c);
}

int swap_points(gsp_t *c)
{
    native::hit(shuffled);
    const auto table = c->r[A3];
    c->r[A0] = table + 32u * c->r[A0];
    c->r[A4] = gsp_add(c, 32u * c->r[A2], table, 0);
    c->r[A14] = native::mov_ld(c, c->r[A0], 1);
    gsp_st(c, c->r[A0], 1, gsp_ld(c, c->r[A4], 1));
    gsp_st(c, c->r[A4], 1, c->r[A14]);
    if (--c->r[A2]) return choose_swap(c);
    return returns(c);
}

}  // namespace

bool register_screen_transition(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    random_index = s("RNDRNG0");
    screen = {s("GAMSTATE"), s("WHAT_SPEED"), s("WHICH_WAY"), s("LINE_1"), s("LINE_START"), s("TOP_LEFT"),
              s("BOT_RIGHT"), s("WHICH_SCREEN"), s("which_pal"), s("HORZTRN1P"), s("pal_getf"), s("pal_clean"),
              s("get_all_buttons_cur2"), s("triple_sound"), s("GETPRC"), s("PRCSLP"), s("MOVE_LINE"),
              s("LINES"), s("SET_INITIAL_LINES"), s("DUMRETS"), s("SCREEN::NO_SOUNDS"), s("NO_SOUNDS2"),
              s("#NO_SLEEP_BETWEEN1"), s("#NO_SLEEP_BETWEEN2"), s("NO_CLEAR_OUT_PALS")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("RANDOMIZE_TABLES"), shuffle_table, "RANDOMIZE_TABLES"}, {s("RAND_NEXT_POINT"), choose_swap, "RAND_NEXT_POINT"},
        {kShuffledIndex, swap_points, "RANDOMIZE_TABLES: swap"}, {kShuffleDone, returns, "RANDOMIZE_TABLES: done"},
        {s("OPEN_SCREEN_LINE"), open_lines, "OPEN_SCREEN_LINE"}, {s("CLOSE_SCREEN_LINE"), close_lines, "CLOSE_SCREEN_LINE"},
        {screen.init, initial_lines, "SET_INITIAL_LINES"}, {kOpenPalette, palette_ready<true>, "OPEN_SCREEN_LINE: palette"},
        {kClosePalette, palette_ready<false>, "CLOSE_SCREEN_LINE: palette"}, {kCloseButtons, close_after_buttons, "CLOSE_SCREEN_LINE: buttons"},
        {kOpenInit, start_transition<true>, "OPEN_SCREEN_LINE: start"}, {kCloseInit, start_transition<false>, "CLOSE_SCREEN_LINE: start"},
        {screen.top_sound, create_bar<true>, "DO_LINES: create top down"}, {screen.bottom_sound, create_bar<false>, "DO_LINES: create bottom up"},
        {kTopCreated, bar_created<true>, "DO_LINES: created top down"}, {kBottomCreated, bar_created<false>, "DO_LINES: created bottom up"},
        {screen.top_wake, next_bar<true>, "DO_LINES: next top down"}, {screen.bottom_wake, next_bar<false>, "DO_LINES: next bottom up"},
        {kFinishWake, finish_transition, "EXIT_CLOSE_LINE: wake"}, {screen.done, return_to_transition_caller, "NO_CLEAR_OUT_PALS"}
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
