// SCREEN.ASM: open or close the screen by starting one MOVE_LINE process per bar.
#include "game/integer_math.h"
#include "game/match_flow.h"
#include "game/background.h"
#include "game/sound_effects.h"
#include "game/display.h"
#include "game/dirq.h"
#include "game/high_scores.h"
#include "game/held_controls.h"
#include "game/match_setup.h"
#include "game/mproc.h"
#include "game/palette.h"
#include "game/progress_ladder.h"
#include "game/screen_bars.h"
#include "game/screen_effects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
struct {
    uint32_t state, speed, direction, first, start, top, bottom, which_screen, which_pal;
    uint32_t palette, sleep, move, lines, init, idle;
    uint32_t top_wake, bottom_wake, finish_wake;
} screen;

std::array<uint32_t, static_cast<unsigned>(PanelExit::count)> panel_returns;

struct {
    uint32_t halt, dtype, special, x, y, bounds, backgrounds, bits;
} pixel;
native::Probe wipe_setup("SET_UP_PIXEL_WIPE: draw background"), wipe_reset("RESET_FROM_PIXEL_WIPE: enable page flip");

constexpr uint32_t kFullWidth = 400u << 16, kBottomEdge = 254u << 16;
using native::hit;
using native::Probe;
Probe opened("OPEN_SCREEN_LINE"), closed("CLOSE_SCREEN_LINE"), bar("DO_LINES: a bar"),
    fast("CLOSE_SCREEN_LINE: half duration"), normal("CLOSE_SCREEN_LINE: full duration"),
    down("DO_LINES: top down"), up("DO_LINES: bottom up"), sounded("DO_LINES: line sound"),
    delayed("DO_LINES: sleep between bars"), immediate("DO_LINES: no delay"), cleaned("OPEN_SCREEN_LINE: palettes cleaned"),
    imported_panel("panel transition: restored from snapshot");

} // namespace

void bind_panel_returns(const Symbols &s)
{
    const auto scroll_return = s("EXIT_PROGRESS") + 112;
    // JSRP occupies 112 bits, followed by CALLA del_progress_icon and RETP.
    if (scroll_return + 96 != s("WHICH_MUSIC") && s.error.empty())
        s.error = "unexpected layout of the EXIT_PROGRESS process return";
    panel_returns = {
        s("ATTRACT::DO_HINTS.after_close_screen_line"), s("ATTRACT::NEXT_HINT.after_open_screen_line"),
        s("PROGRESS::NO_IT_IS_NOT_8_ON_1.after_open_screen_line"),
        s("SELECT::__blk361#belt_is_set.after_close_screen_line"),
        s("WRESTLE::meter_pointers_set.after_open_progress_screen"), s("ATTRACT::__blk39#bug.after_close_progress_screen"),
        scroll_return, s("SELECT::__blk361#type_set.after_close_progress_screen")
    };
}

uint32_t legacy_panel_return(PanelExit exit) { return panel_returns[static_cast<unsigned>(exit)]; }

bool prepare_panel_transition(gsp_t *c, PanelTransition transition)
{
    if (!translated_modules()) return reserve_presentation(c, Process(c).base, transition, transition.words());
    if (transition.has_image_task()) save_process_word(c, transition.image_task);
    const auto parent = legacy_panel_return(transition.exit);
    if (transition.exit == PanelExit::scroll_doors_closed) save_process_word(c, parent);
    else push_process_return(c, parent);
    return true;
}

const PanelTransition *resume_panel_transition(gsp_t *c, bool doors)
{
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return nullptr;
    if (const auto *transition = slot->presentation_if<PanelTransition>())
        return transition->uses_doors() == doors ? transition : nullptr;
    if (slot->presentation) return nullptr;
    const auto header = read_presentation_words(c, owner, 1);
    if (!header || !(*header)[0]) return nullptr;
    for (unsigned i = 0; i < panel_returns.size(); ++i) {
        if (panel_returns[i] != (*header)[0]) continue;
        PanelTransition transition{static_cast<PanelExit>(i)};
        if (transition.uses_doors() != doors) return nullptr;
        if (transition.has_image_task()) {
            const auto words = read_presentation_words(c, owner, transition.words());
            if (!words) return nullptr;
            transition.image_task = (*words)[1];
            if (transition.image_task && !presentation_task(c, transition.image_task)) return nullptr;
        }
        restore_presentation(*slot, transition);
        hit(imported_panel);
        return slot->presentation_if<PanelTransition>();
    }
    return nullptr;
}

int finish_panel_transition(gsp_t *c, const PanelTransition &transition)
{
    const auto [exit, image_task] = transition;
    const auto words = transition.words();
    auto *slot = presentation_task(c, Process(c).base);
    if (!slot) return invalid_presentation(c);
    finish_presentation(c, *slot, words);
    switch (exit) {
    case PanelExit::hints_closed: return finish_hints_panels(c, false);
    case PanelExit::hints_opened: return finish_hints_panels(c, true);
    case PanelExit::progress_opened: return finish_progress_opening(c, image_task);
    case PanelExit::selection_lines_closed: return finish_selected_lines(c);
    case PanelExit::match_opened: return finish_match_opening(c, image_task);
    case PanelExit::gameplay_doors_closed: return finish_gameplay_panels(c);
    case PanelExit::scroll_doors_closed: return finish_ladder_scroll(c);
    case PanelExit::selection_doors_closed: return finish_selected_doors(c);
    case PanelExit::count: break;
    }
    return invalid_presentation(c);
}

void prepare_screen_bars(gsp_t *c, uint32_t even_origin, uint32_t odd_origin, uint32_t size)
{
    auto at = screen.first;
    for (unsigned pair = 0; pair < 4; ++pair) {
        for (const auto value : {even_origin, size, odd_origin, size}) {
            wr_long(c, at, value);
            at += 32;
        }
    }
    wr_long(c, screen.which_screen, screen.lines);
}

namespace {

void initial_lines(gsp_t *c)
{
    prepare_screen_bars(c, c->r[A3], c->r[A1], c->r[A0]);
    c->r[A2] = screen.first + 16 * 32;
    c->r[A1] = screen.lines;
    GSP_NZ(c, screen.lines);
    c->v = 0;
}

int finish_transition(gsp_t *c)
{
    wr_long(c, screen.which_screen, screen.idle);
    wr_long(c, screen.top, 0);
    wr_long(c, screen.bottom, 0);
    c->r[A1] = rd_long(c, screen.start);
    if (gsp_sub(c, c->r[A1], screen.first, 0)) {
        hit(cleaned);
        clean_game_palettes(c);
    }
    if (!translated_modules()) {
        const auto *transition = resume_panel_transition(c, false);
        if (!transition) return invalid_presentation(c);
        c->r[A7] = screen.init;
        return finish_panel_transition(c, *transition);
    }
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = screen.init; // The label following RETP.
    if (resume_ladder_opening(c, program_counter(c))) return 1;
    return resume_game_flow(c);
}

template<bool TopDown> int emit_bars(gsp_t *c, ProcessTask task)
{
    auto &locals = task.locals;
    while (locals.a10 != (TopDown ? 7u : 0u)) {
        hit(bar);
        if (rd_word(c, screen.state) != eq::game::INAMODE) {
            hit(sounded);
            if (!play_task_sound(c, 18)) return 1;
        }
        if (!spawn_process(c, task.slot, 0, screen.move, locals) &&
            !create_child_with_diagnostics(c, task.slot, 0, screen.move, locals, 0)) return 1;
        if (locals.a9) {
            hit(delayed);
            return sleep_task(c, screen.sleep, locals.a9, TopDown ? screen.top_wake : screen.bottom_wake, locals);
        }
        hit(immediate);
        locals.a10 += TopDown ? 1u : -1u;
    }
    return sleep_task(c, screen.sleep, locals.a8 - locals.a9 + 2, screen.finish_wake, locals);
}

template<bool TopDown> int next_bar(gsp_t *c)
{
    if (!translated_modules() && !resume_panel_transition(c, false)) return invalid_presentation(c);
    auto task = read_process_task(c);
    task.locals.a10 += TopDown ? 1u : -1u;
    return emit_bars<TopDown>(c, task);
}

template<bool Opening> int start_transition(gsp_t *c)
{
    ProcessTask task{Process(c).base, current_process_locals(c)};
    auto &locals = task.locals;
    if constexpr (Opening) {
        hit(opened);
        locals.a8 = static_cast<int16_t>(read_raw(c, screen.speed, 16));
    } else {
        hit(closed);
        bool halve = rd_word(c, screen.state) == eq::game::INAMODE;
        if (!halve) halve = poll_held_controls(c) != 0;
        if (halve) {
            hit(fast);
            locals.a8 >>= 1;
        } else hit(normal);
        wr_word(c, screen.speed, locals.a8);
    }
    const auto color = load_palette_color(c, screen.palette);
    wr_word(c, screen.which_pal, color);
    wr_long(c, screen.start, screen.first + (Opening ? 64u : 0u));
    prepare_screen_bars(c, 0, Opening ? 0 : kFullWidth, Opening ? kFullWidth : 0);
    locals.a11 = signed_quotient(kFullWidth, locals.a8).value;
    const bool top_down = static_cast<int32_t>(locals.a9) < 0;
    if constexpr (Opening) {
        locals.a11 = 0u - locals.a11;
        wr_long(c, top_down ? screen.bottom : screen.top, top_down ? 0u - kBottomEdge : kBottomEdge);
    }
    wr_word(c, screen.direction, locals.a9);
    if (top_down) {
        hit(down);
        locals.a9 = 0u - locals.a9;
        locals.a10 = 1;
        return emit_bars<true>(c, task);
    }
    hit(up);
    locals.a10 = 6;
    return emit_bars<false>(c, task);
}

template<bool Opening> int start_saved_transition(gsp_t *c)
{
    if (!translated_modules()) {
        const auto *transition = resume_panel_transition(c, false);
        if (!transition || transition->opens() != Opening) return invalid_presentation(c);
    }
    return start_transition<Opening>(c);
}

}  // namespace

bool prepare_pixel_wipe(gsp_t *c)
{
    native::hit(wipe_setup);
    push_word(c, c->r[A0]); // background module
    wr_word(c, pixel.halt, 0);
    wr_word(c, pixel.dtype, 0);
    write_frame_word(c, FrameWord::sky, 0);
    wr_long(c, pixel.x, 0);
    wr_long(c, pixel.y, 0);
    wr_word(c, pixel.special, 1);
    wr_long(c, pixel.bounds, eq::display::SCRNEND);
    { Frame frame(c); disable_page_flip(c); }
    { Frame frame(c); clear_display_objects(c); }
    { Frame frame(c); clear_background_bits(c, pixel.bits); }
    wr_long(c, pixel.bounds, eq::display::SCRNEND);
    wr_long(c, pixel.x, 0);
    wr_long(c, pixel.y, 0);
    c->r[A0] = pop_word(c);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    wr_long(c, pixel.backgrounds, c->r[A0]);
    // JAUC BGND_UD1 shares this routine's stack frame.
    return update_main_background(c);
}

void finish_pixel_wipe(gsp_t *c)
{
    native::hit(wipe_reset);
    wr_word(c, pixel.special, 0);
    c->z = 1;
    c->r[A0] = 1;
    write_frame_word(c, FrameWord::flip_mode, 1);
}

int move_screen_lines(gsp_t *c, PanelTransition transition)
{
    if (transition.uses_doors()) return invalid_presentation(c);
    if (!prepare_panel_transition(c, transition)) return 1;
    return transition.opens() ? start_transition<true>(c) : start_transition<false>(c);
}

void bind_screen_lines(const Symbols &s)
{
    screen = {s("GAMSTATE"), s("WHAT_SPEED"), s("WHICH_WAY"), s("LINE_1"), s("LINE_START"), s("TOP_LEFT"),
              s("BOT_RIGHT"), s("WHICH_SCREEN"), s("which_pal"), s("HORZTRN1P"),
              s("PRCSLP"), s("MOVE_LINE"),
              s("LINES"), s("SET_INITIAL_LINES"), s("DUMRETS"), s("SCREEN::NO_SOUNDS.wake"), s("SCREEN::NO_SOUNDS2.wake"), s("SCREEN::EXIT_CLOSE_LINE.wake")};
}

bool register_screen_transition(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_background_scene(s);
    bind_panel_returns(s);
    bind_sound_effects(s);
    bind_palette_allocation(s);
    bind_random(s);
    bind_held_controls(s);
    bind_process_lists(s);
    if (!bind_display_dma(s)) return false;
    pixel = {s("HALT"), s("dtype"), s("special_screen"), s("WORLDTLX"), s("WORLDTLY"),
             s("SCRNLR"), s("BAKMODS"), s("BAKBITS")};
    bind_screen_lines(s);
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("SET_UP_PIXEL_WIPE"), [](gsp_t *c) { return prepare_pixel_wipe(c) ? returns(c) : 1; }, "SET_UP_PIXEL_WIPE"},
        {s("RESET_FROM_PIXEL_WIPE"), [](gsp_t *c) { finish_pixel_wipe(c); return returns(c); }, "RESET_FROM_PIXEL_WIPE"},
        {s("OPEN_SCREEN_LINE"), start_saved_transition<true>, "OPEN_SCREEN_LINE"},
        {s("CLOSE_SCREEN_LINE"), start_saved_transition<false>, "CLOSE_SCREEN_LINE"},
        {screen.init, [](gsp_t *c){ initial_lines(c); return returns(c); }, "SET_INITIAL_LINES"}
    };
    const Entry processes[] = {
        {screen.top_wake, next_bar<true>, "DO_LINES: next top down"}, {screen.bottom_wake, next_bar<false>, "DO_LINES: next bottom up"},
        {screen.finish_wake, finish_transition, "EXIT_CLOSE_LINE: wake"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : processes) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    for (const auto &[addr, fn, name] : entries) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return register_pixel_dissolve(s);
}
}  // namespace wwf::game
