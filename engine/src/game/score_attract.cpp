// ATTRACT.ASM show_hstd keeps the scrolling and input counters in the original process.
#include "game/button_wait.h"
#include "game/high_scores.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
using Table = ScoreTable;
struct Page {
    uint32_t after_print, reveal, after_reveal, ready, after_input;
};
struct Scroll {
    uint32_t poll, clipped, stop, pause, entries;
};
struct {
    uint32_t entry, module, bad_audit, sleep, starting, filled;
    std::array<uint32_t,5> tables;
    std::array<Page,5> pages;
    std::array<Scroll,2> scrolling;
} show;
native::Probe open("score display: open page"), clamp("score display: last table entry"),
              early("score display: button during scroll"), append("score display: append row"),
              stopped("score display: pause scrolling"), full("score display: table is full"),
              ended("score display: return to attract");
const Page &page(Table table) { return show.pages[static_cast<unsigned>(table)]; }
const Scroll &scroll(Table table) { return show.scrolling[static_cast<unsigned>(table)]; }
bool scrolls(Table table) { return table == Table::intercontinental || table == Table::world; }
constexpr auto first_score_exit = static_cast<unsigned>(ButtonWaitExit::score_intercontinental);
ButtonWaitExit score_wait_exit(unsigned index) { return static_cast<ButtonWaitExit>(first_score_exit + index); }
constexpr auto first_dissolve_exit = static_cast<unsigned>(AttractExit::score_intercontinental);
AttractExit score_dissolve_exit(unsigned index) { return static_cast<AttractExit>(first_dissolve_exit + index); }

int delay(gsp_t *c, unsigned ticks, uint32_t wake)
{
    GSP_NZ(c, ticks);
    c->v = 0;
    return sleep(c, show.sleep, ticks, wake);
}

int open_page(gsp_t *c, Table table)
{
    native::hit(open);
    if (!call_cpp<prepare_pixel_wipe>(c, {{A0, show.module}})) return 1;
    if (scrolls(table)) c->r[A5] = 1;
    if (!show_score_page(c, table, page(table).after_print)) return 1;
    return sleep(c, show.sleep, 1, page(table).reveal); // SLEEPK preserves the drawing flags.
}

int begin(gsp_t *c)
{
    ScoreValidation result{};
    for (const auto descriptor : show.tables) result = repair_score_table(c, descriptor, show.bad_audit);
    publish_score_validation(c, show.tables.back(), result);
    return open_page(c, Table::intercontinental);
}

template<Table Kind> int reveal_page(gsp_t *c)
{
    if (!begin_attract_return(c, score_dissolve_exit(static_cast<unsigned>(Kind)))) return invalid_presentation(c);
    return begin_pixel_dissolve(c);
}

int wait_for_page(gsp_t *c, Table table)
{
    if (scrolls(table)) { Frame frame(c); stop_score_objects(c); }
    return start_attract_button_wait(c, score_wait_exit(static_cast<unsigned>(table)), 5 * eq::display::TSEC);
}

template<Table Kind> int page_ready(gsp_t *c)
{
    if constexpr (Kind == Table::tag || Kind == Table::pin || Kind == Table::streak)
        return wait_for_page(c, Kind);
    const auto &list = scroll(Kind);
    c->r[A9] = gsp_sub(c, rd_word(c, show.starting), 1, 0);
    wr_word(c, show.starting, c->r[A9]);
    gsp_sub(c, c->r[A9], list.entries - 6, 0);
    if (static_cast<int32_t>(c->r[A9]) >= static_cast<int32_t>(list.entries - 6)) {
        native::hit(clamp);
        c->r[A9] = list.entries - 1;
        wr_word(c, show.starting, c->r[A9]);
    }
    wr_word(c, show.filled, 0);
    c->r[A11] = 4;
    c->r[A10] = 36;
    return delay(c, 1, list.poll);
}

int append_row(gsp_t *c, Table table)
{
    native::hit(append);
    c->r[A9] = gsp_add(c, c->r[A9], 1, 0);
    wr_word(c, show.starting, c->r[A9]);
    push_word(c, c->r[A11]);
    const bool drawn = table == Table::intercontinental ? call_cpp<append_inter_row>(c) : call_cpp<append_world_row>(c);
    if (!drawn || !call_cpp<scroll_score_objects>(c)) return 1;
    c->r[A11] = pop_word(c);
    c->r[A10] = 34;
    return delay(c, 1, scroll(table).poll);
}

template<Table Kind> int poll_rows(gsp_t *c)
{
    if (poll_held_controls(c)) {
        native::hit(early);
        return wait_for_page(c, Kind);
    }
    if (--c->r[A10]) return delay(c, 1, scroll(Kind).poll);
    push_word(c, c->r[A11]);
    if (!call_cpp<clip_score_objects>(c)) return 1;
    c->r[A11] = pop_word(c);
    return delay(c, 1, scroll(Kind).clipped);
}

template<Table Kind> int after_clipping(gsp_t *c)
{
    const auto &list = scroll(Kind);
    c->r[A9] = rd_word(c, show.starting);
    gsp_sub(c, c->r[A9], list.entries - 1, 0);
    if (static_cast<int32_t>(c->r[A9]) >= static_cast<int32_t>(list.entries - 1)) return wait_for_page(c, Kind);
    c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);
    if (c->r[A11]) return append_row(c, Kind);
    native::hit(stopped);
    c->r[A11] = 3;
    return delay(c, 0x15, list.stop);
}

template<Table Kind> int stop_rows(gsp_t *c)
{
    push_word(c, c->r[A11]);
    { Frame frame(c); stop_score_objects(c); }
    c->r[A11] = pop_word(c);
    c->r[A8] = 85;
    return delay(c, 1, scroll(Kind).pause);
}

template<Table Kind> int poll_pause(gsp_t *c)
{
    if (poll_held_controls(c)) {
        native::hit(early);
        return wait_for_page(c, Kind);
    }
    if (--c->r[A8]) return delay(c, 1, scroll(Kind).pause);
    c->r[A0] = rd_word(c, show.filled);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (c->r[A0]) {
        native::hit(full);
        return wait_for_page(c, Kind);
    }
    return append_row(c, Kind);
}
} // namespace

int finish_score_dissolve(gsp_t *c, AttractExit exit)
{
    const auto index = static_cast<unsigned>(exit) - first_dissolve_exit;
    { Frame frame(c); finish_pixel_wipe(c); }
    return delay(c, eq::display::TSEC / 2, show.pages[index].ready);
}

bool resume_score_dissolve(gsp_t *c, uint32_t parent)
{
    if (!show.entry || !find_native(show.entry)) return false;
    for (unsigned i = 0; i < show.pages.size(); ++i) if (show.pages[i].after_reveal == parent) {
        finish_score_dissolve(c, score_dissolve_exit(i));
        return true;
    }
    return false;
}

int finish_score_button_wait(gsp_t *c, ButtonWaitExit exit)
{
    const auto i = static_cast<unsigned>(exit) - first_score_exit;
    if (scrolls(static_cast<Table>(i)) &&
        !call_cpp<remove_masked_processes>(c, {{A0,eq::game::FLASH_PID},{A1,~0u}})) return 1;
    if (i + 1 < show.pages.size()) return open_page(c, static_cast<Table>(i + 1));
    native::hit(ended);
    c->r[A7] = show.module;
    if (!translated_modules()) {
        if (end_nested_screen(c, {NestedScreenExit::score_attract})) return resume_attract_after_scores(c);
        return invalid_presentation(c);
    }
    set_program_counter(c, restore_process_word(c));
    return 1;
}

bool resume_score_button_wait(gsp_t *c, uint32_t parent)
{
    if (!show.entry || !find_native(show.entry)) return false;
    for (unsigned i = 0; i < show.pages.size(); ++i) if (show.pages[i].after_input == parent) {
        finish_score_button_wait(c, score_wait_exit(i));
        return true;
    }
    return false;
}

int start_score_attract(gsp_t *c)
{
    const auto *entry = find_native_entry(program_counter(c));
    return entry && entry->fn == begin ? begin(c) : 1;
}

bool register_score_attract(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_held_controls(s);
    show.entry=s("show_hstd"); show.module=s("ATTRACT::hstd_mod"); show.bad_audit=s("BAD_AUD");
    show.tables={s("PIN_SPEED_TAB"),s("STREAK_TAB"),s("BEATEN_TAB"),s("INTER_TAB"),s("TAG_TAB")};
    show.sleep=s("PRCSLP"); show.starting=s("starting_num"); show.filled=s("not_blank");
    show.pages = {{
        {s("ATTRACT::show_hstd.after_print_inter"),s("ATTRACT::show_hstd.wake1"),s("ATTRACT::show_hstd.after_blow_0_to_1"),
         s("ATTRACT::show_hstd.wake2"),s("ATTRACT::JUST_WAIT_I.after_wait_on_butn")},
        {s("ATTRACT::JUST_WAIT_I.after_print_beaten"),s("ATTRACT::JUST_WAIT_I.wake1"),s("ATTRACT::JUST_WAIT_I.after_blow_0_to_1"),
         s("ATTRACT::JUST_WAIT_I.wake2"),s("ATTRACT::JUST_WAIT.after_wait_on_butn.1")},
        {s("ATTRACT::JUST_WAIT.after_print_tag"),s("ATTRACT::JUST_WAIT.wake1"),s("ATTRACT::JUST_WAIT.after_blow_0_to_1.1"),
         s("ATTRACT::JUST_WAIT.wake2"),s("ATTRACT::JUST_WAIT.after_wait_on_butn.2")},
        {s("ATTRACT::JUST_WAIT.after_print_hscores"),s("ATTRACT::JUST_WAIT.wake3"),s("ATTRACT::JUST_WAIT.after_blow_0_to_1.2"),
         s("ATTRACT::JUST_WAIT.wake4"),s("ATTRACT::JUST_WAIT.after_wait_on_butn.3")},
        {s("ATTRACT::JUST_WAIT.after_print_winstreaks"),s("ATTRACT::JUST_WAIT.wake5"),s("ATTRACT::JUST_WAIT.after_blow_0_to_1.3"),
         s("ATTRACT::JUST_WAIT.wake6"),s("ATTRACT::JUST_WAIT.after_wait_on_butn.4")}
    }};
    show.scrolling = {{
        {s("ATTRACT::WAIT_ON_THOSE_BUTS_I.wake1"),s("ATTRACT::WAIT_ON_THOSE_BUTS_I.wake2"),
         s("ATTRACT::DELAY_SCROLL_I.wake"),s("ATTRACT::MORE_WAITING_I.wake"),eq::hstd_asm::INTER_TAB_ENTRIES},
        {s("ATTRACT::WAIT_ON_THOSE_BUTS.wake1"),s("ATTRACT::WAIT_ON_THOSE_BUTS.wake2"),
         s("ATTRACT::DELAY_SCROLL.wake"),s("ATTRACT::MORE_WAITING.wake"),eq::hstd_asm::BEATEN_TAB_ENTRIES}
    }};
    for (unsigned i = 0; i < show.pages.size(); ++i) bind_button_wait_return(score_wait_exit(i), show.pages[i].after_input);
    for (unsigned i = 0; i < show.pages.size(); ++i) bind_attract_return(score_dissolve_exit(i), show.pages[i].after_reveal);
    const auto &stages=show.pages;
    const auto &inter=show.scrolling[0], &world=show.scrolling[1];
    const std::pair<uint32_t,gsp_native_fn> entries[]{
        {stages[0].reveal,reveal_page<Table::intercontinental>},{stages[0].ready,page_ready<Table::intercontinental>},
        {stages[1].reveal,reveal_page<Table::world>},{stages[1].ready,page_ready<Table::world>},
        {stages[2].reveal,reveal_page<Table::tag>},{stages[2].ready,page_ready<Table::tag>},
        {stages[3].reveal,reveal_page<Table::pin>},{stages[3].ready,page_ready<Table::pin>},
        {stages[4].reveal,reveal_page<Table::streak>},{stages[4].ready,page_ready<Table::streak>},
        {inter.poll,poll_rows<Table::intercontinental>},{inter.clipped,after_clipping<Table::intercontinental>},
        {inter.stop,stop_rows<Table::intercontinental>},{inter.pause,poll_pause<Table::intercontinental>},
        {world.poll,poll_rows<Table::world>},{world.clipped,after_clipping<Table::world>},
        {world.stop,stop_rows<Table::world>},{world.pause,poll_pause<Table::world>}
    };
    if (!error.empty()) return false;
    if (!register_native_entry(show.entry, begin, "show_hstd")) {
        error="cannot register show_hstd"; return false;
    }
    for (auto [address,fn] : entries) if (!register_native_entry(address,fn,"attract high-score tables")) {
        error="cannot register score display";
        return false;
    }
    return true;
}
} // namespace wwf::game
