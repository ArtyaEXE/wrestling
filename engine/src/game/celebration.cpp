// FIREWORK.ASM and STORIES.ASM: the title celebration and the winner's illustrated story.
#include "game/text_render.h"
#include "game/crowd_tracks.h"
#include "game/match_flow.h"
#include "game/background.h"
#include "game/display.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "game/screen_wipe.h"
#include "game/sound_port.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game
{
namespace
{
namespace G = eq::game;
namespace D = eq::display;
struct {
    uint32_t fade, up, processes, fizzle, bog, crowd, flare;
    uint32_t pan, camera, burst, sleep, after, dark;
    uint32_t white, pan_wake, burst_wake, cheer_wake, end_wake;
} fire;
struct {
    uint32_t status, choice, fade, flip, bg, mods, mugs;
    uint32_t logos, belt, pages, style, buffer;
    uint32_t y, id, sleep, story, after, print_after;
    uint32_t wipe_wake, leave, page_min, page_input, page_end;
} story;
native::Probe fireworks_burst("title celebration: launch burst"), story_page("winner story: draw page"),
    story_pages_returned("winner story: direct return from pages");
constexpr uint32_t flare_sound = 1244; // FIREWORK.ASM FLR_FW_SND
constexpr uint32_t xy(uint32_t x, uint32_t y) { return (x << 16) | y; }

struct CelebrationWake {
    uint32_t burst_ticks;
    uint32_t wait_ticks;
};

CelebrationWake resume_celebration(gsp_t *c)
{
    if (c->running_slice != GSP_DIRECT_TASK) return {c->r[A8], c->r[A9]};
    const Process task(c);
    return {rd_long(c, task.base + eq::mproc::PA8), rd_long(c, task.base + eq::mproc::PA9)};
}

bool flash_and_sound(gsp_t *c)
{
    {
        Frame f(c);
        flash_wrestling_screen(c, FlashColor::white);
    }
    return call_sound_word(c, flare_sound);
}

int light_flares(gsp_t *c)
{
    auto &r = c->r;
    for (auto id : {G::ANNC_PID, G::METER_PID, G::TIMER_PID, G::FLASH_PID, G::ICON_PID, G::SMOVE_PID,
                    G::PINHIM_ANIM_PID, G::REWIRE_PID, G::ZSHIFT_PID, G::GETUP_PID, G::FLASH_COMBO_PID,
                    G::FLASH_COMBO_PID + 1, G::CYCPID, G::FX_PID, G::ADD_INIT_PID, G::OVRHED_PID})
        if (!call_cpp<remove_process_class>(c, {{A0, id}})) return 1;
    knockout_drones(c, fire.processes);
    for (auto id : {G::CLSNEUT | G::TYPTEXT | G::SUBMES1, G::CLSNEUT | G::TYPNEUT | G::SUBMFRAME,
                    G::CLSNEUT | G::TYPNEUT | G::SUBLBAR, G::TYPTIMERDIGIT, G::TYPWWFICON, G::CLSDEAD, G::TYPPINHIM,
                    G::TYPPERFECT}) {
        Frame f(c);
        delete_objects_by_id(c, id);
    }
    wr_word(c, fire.bog, 0);
    set_process_ticks(c, rd_long(c, fire.crowd), 1);
    clean_game_palettes(c);
    if (!flash_and_sound(c)) return 1;
    r[A9] = xy(798, 128);
    for (r[A10] = 12; r[A10]; --r[A10]) {
        if (!create(c, G::FIREWRK_PID, fire.flare)) return 1;
        r[A9] += xy(50, 0);
    }
    for (auto pos : {xy(770, 148), xy(753, 168), xy(736, 188), xy(719, 208), xy(702, 228), xy(1372, 148), xy(1389, 168),
                     xy(1406, 188), xy(1423, 208), xy(1440, 228)}) {
        r[A9] = pos;
        if (!create(c, G::FIREWRK_PID, fire.flare)) return 1;
    }
    r[A10] = 0;
    r[A11] = 64;
    if (!create(c, 0, fire.up)) return 1;
    return sleep(c, fire.sleep, 16, fire.white);
}

int second_flash(gsp_t *c)
{
    if (!flash_and_sound(c)) return 1;
    return sleep(c, fire.sleep, D::TSEC, fire.pan_wake);
}

int launch_burst(gsp_t *c, uint32_t remaining)
{
    native::hit(fireworks_burst);
    if (!create(c, 0, fire.burst)) return 1;
    c->r[A0] = 6;
    draw_zero_to(c, c->r[A0]);
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    c->r[A8] = gsp_sub(c, remaining, c->r[A0], 0);
    return sleep(c, fire.sleep, c->r[A0], fire.burst_wake);
}

int begin_pan(gsp_t *c)
{
    wr_word(c, fire.pan, 0);
    if (!create(c, 0, fire.camera)) return 1;
    c->r[A8] = 6 * D::TSEC;
    return launch_burst(c, 6 * D::TSEC);
}

int cheer_crowd(gsp_t *c, uint32_t remaining)
{
    c->r[A9] = remaining;
    if (static_cast<int32_t>(remaining) <= 0) {
        c->r[A0] = 1;
        wr_word(c, fire.fizzle, 1);
        return sleep(c, fire.sleep, D::TSEC, fire.end_wake);
    }
    for (int reg = A0; reg <= A9; ++reg)
        push_word(c, c->r[reg]);
    if (!call_cpp<crowd_cheer>(c, {{A3, 1}})) return 1;
    for (int reg = A9; reg >= A0; --reg)
        c->r[reg] = pop_word(c);
    return sleep(c, fire.sleep, 15, fire.cheer_wake);
}

int next_burst(gsp_t *c)
{
    const auto remaining = resume_celebration(c).burst_ticks;
    if (static_cast<int32_t>(remaining) > 0) return launch_burst(c, remaining);
    c->r[A0] = 1;
    wr_word(c, fire.pan, 1);
    return cheer_crowd(c, 2 * D::TSEC);
}

bool story_button(gsp_t *c)
{
    if (owns_process_frame(c)) return current_player_buttons(c, 0) || current_player_buttons(c, 1);
    for (uint32_t side = 0; side < 2; ++side) {
        c->r[A0] = side;
        {
            Frame f(c);
            get_but_val_cur(c);
        }
        set_result_flags(c, c->r[A0]);
        if (c->r[A0]) return true;
    }
    return false;
}

bool story_waiting(gsp_t *c)
{
    const auto ticks = resume_celebration(c).wait_ticks;
    if (story_button(c)) return false;
    // PA9 is also the countdown in the original snapshot format.
    c->r[A9] = ticks - 1;
    return ticks != 1;
}

int finish_story(gsp_t *c)
{
    if (story_waiting(c)) return sleep(c, story.sleep, 1, story.leave);
    for (auto id : {G::CLSMK3, G::TYPWCCOUNT}) {
        Frame f(c);
        delete_objects_by_id(c, id);
    }
    restore_process_registers(c, {A2, A1, A0});
    return finish_winner_story(c, story.after);
}

int return_from_page(gsp_t *c)
{
    c->r[A7] = story.print_after;
    if (translated_modules()) {
        set_program_counter(c, restore_process_word(c));
        if (program_counter(c) != legacy_nested_screen_return(NestedScreenExit::story_pages) || !find_native(story.story)) return 1;
    } else {
        if (!end_nested_screen(c, {NestedScreenExit::story_pages})) return invalid_presentation(c);
        native::hit(story_pages_returned);
    }
    c->r[A9] = 15 * D::TSEC;
    return sleep(c, story.sleep, 1, story.leave);
}

int end_pages(gsp_t *c)
{
    restore_process_registers(c, {A4, A3, A2, A1, A0});
    return sleep(c, story.sleep, D::TSEC / 2, story.page_end);
}

int draw_page(gsp_t *c, uint32_t cursor)
{
    auto &r = c->r;
    native::hit(story_page);
    uint32_t y = 90;
    for (; y < 230; y += 12) {
        const auto line = rd_long(c, cursor);
        cursor += 32;
        if (!line) return end_pages(c);
        r[A0] = line;
        r[A1] = cursor;
        r[A3] = y;
        {
            const Frame f(c);
            decompress_message(c, story.buffer);
        }
        if (!call_cpp<setup_message>(c, {{A2, story.style}})) return 1;
        wr_word(c, story.y, y);
        r[A14] = G::TYPWCCOUNT;
        wr_word(c, story.id, r[A14]);
        save_process_registers(c, {A1, A3});
        {
            Frame f(c);
            if (!print_left_text(c, story.buffer)) return 1;
        }
        restore_process_registers(c, {A3, A1});
    }
    r[A3] = y;
    save_process_registers(c, {A0, A1});
    return sleep(c, story.sleep, 5 * D::TSEC, story.page_min);
}

int start_pages(gsp_t *c)
{
    save_process_registers(c, {A0, A1, A2, A3, A4});
    return draw_page(c, c->r[A1]);
}

int page_minimum(gsp_t *c)
{
    save_process_registers(c, {A9});
    c->r[A9] = 15 * D::TSEC;
    return sleep(c, story.sleep, 1, story.page_input);
}

int advance_page(gsp_t *c)
{
    if (story_waiting(c)) return sleep(c, story.sleep, 1, story.page_input);
    restore_process_registers(c, {A9, A1, A0});
    const auto cursor = c->r[A1];
    c->r[A0] = rd_long(c, cursor);
    if (!c->r[A0]) return end_pages(c);
    save_process_registers(c, {A1});
    {
        Frame f(c);
        delete_objects_by_id(c, G::TYPWCCOUNT);
    }
    restore_process_registers(c, {A1});
    return draw_page(c, c->r[A1]);
}

bool story_sprite(gsp_t *c, uint32_t x, uint32_t y, uint32_t image, bool flipped)
{
    return call_cpp<begin_object>(c, {{A0, x << 16},
                                      {A1, y << 16},
                                      {A2, image},
                                      {A3, 0},
                                      {A4, eq::sys::DMAWNZ | (flipped ? D::M_FLIPH : 0u)},
                                      {A5, G::CLSMK3},
                                      {A6, 0},
                                      {A7, 0}});
}

int show_portrait(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, story.flip, 1);
    clean_game_palettes(c);
    r[A0] = story.bg;
    wr_long(c, story.mods, r[A0]);
    if (!call_cpp<update_main_background>(c)) return 1;
    r[A10] = r[A8];
    r[A9] = rd_long(c, story.mugs + r[A10] * 32);
    while ((r[A2] = rd_long(c, r[A9])) != 0) {
        r[A9] += 32;
        if (!story_sprite(c, 378, 175, r[A2], true)) return 1;
    }
    r[A9] += 32;
    const auto logo = rd_long(c, story.logos + r[A10] * 32);
    if (!story_sprite(c, 120 - (rd_word(c, logo + eq::sys::ISIZEX) >> 1),
                      50 - (rd_word(c, logo + eq::sys::ISIZEY) >> 1), logo, false) ||
        !story_sprite(c, 316, 198, story.belt, false))
        return 1;
    r[A1] = rd_long(c, rd_long(c, story.pages + r[A10] * 32));
    return begin_nested_screen(c, NestedScreenExit::story_pages) ? start_pages(c) : 1;
}
} // namespace

int start_fireworks(gsp_t *c)
{
    save_process_registers(c, {A9, A10});
    clean_game_palettes(c);
    c->r[A10] = 0;
    wr_word(c, fire.fizzle, 0);
    c->r[A11] = 32;
    if (!create(c, 0, fire.fade)) return 1;
    return sleep(c, fire.sleep, 30, fire.dark);
}

int start_winner_story(gsp_t *c)
{
    save_process_registers(c, {A0, A1, A2});
    c->r[A14] = story.choice + (rd_word(c, story.status) >> 1) * 16;
    c->r[A8] = rd_word(c, c->r[A14]);
    if (c->r[A8] == 7) {
        if (!translated_modules()) restore_process_registers(c, {A2, A1, A0});
        return finish_winner_story(c, story.after);
    }
    clean_game_palettes(c);
    c->r[A10] = 0;
    c->r[A11] = 32;
    if (!create(c, 0, story.fade)) return 1;
    return sleep(c, story.sleep, 30, story.wipe_wake);
}

bool register_celebration(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_crowd_cheer(s);
    bind_text_render(s);
    bind_nested_screen_returns(s);
    fire = {s("fade_down"),
            s("fade_up"),
            s("process_ptrs"),
            s("fizzle_flare"),
            s("reduce_bog"),
            s("crowd_process"),
            s("firework_flare"),
            s("pan_down"),
            s("pan_around"),
            s("__blk185#animate_fwexp"),
            s("PRCSLP"),
            s("panning_points"),
            s("FIREWORK::do_fireworks.wake"),
            s("FIREWORK::__blk185.do_flare.wake1"),
            s("FIREWORK::__blk185.do_flare.wake2"),
            s("FIREWORK::__blk185.do_exfw_loop.wake"),
            s("FIREWORK::__blk185.cheer_lp.wake"),
            s("FIREWORK::__blk185.clp_done.wake")};
    story = {s("PSTATUS"),
             s("which_player"),
             s("fade_down"),
             s("dpageflip"),
             s("story_bgnd"),
             s("BAKMODS"),
             s("wrestler_mugs"),
             s("w_logos"),
             s("SWWFBLT"),
             s("#wrestler_stories_table"),
             s("#story_line1_setup"),
             s("message_buffer"),
             s("mess_cursy"),
             s("mess_objid"),
             s("PRCSLP"),
             s("show_wrestler_end_story"),
             s("wrestler_hit_special"),
             s("w_logos"),
             s("STORIES::show_wrestler_end_story.wake"),
             s("STORIES::.but_wait.wake"),
             s("STORIES::.print_story_loop.wake"),
             s("STORIES::.w_loop.wake"),
             s("STORIES::.print_story_done.wake")};
    bind_screen_wipe(s, WipeCaller::story, "show_wrestler_end_story", "STORIES::show_wrestler_end_story.after_wipeout",
                     show_portrait);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("do_fireworks"), start_fireworks},
        {fire.dark, light_flares},
        {fire.white, second_flash},
        {fire.pan_wake, begin_pan},
        {fire.burst_wake, next_burst},
        {fire.cheer_wake,
         [](gsp_t *c) {
             return cheer_crowd(c, resume_celebration(c).wait_ticks - 15);
         }},
        {fire.end_wake,
         [](gsp_t *c) {
             restore_process_registers(c, {A10, A9});
             return finish_fireworks(c, fire.after);
         }},
        {story.story, start_winner_story},
        {story.wipe_wake, [](gsp_t *c) { return begin_screen_wipe(c, WipeCaller::story); }},
        {s("print_story"), start_pages},
        {story.page_min, page_minimum},
        {story.page_input, advance_page},
        {story.page_end, return_from_page},
        {story.leave, finish_story}};
    if (!error.empty()) return false;
    for (auto [pc, fn] : entries)
        if (!register_native_entry(pc, fn, "title celebration")) {
            error = "cannot register title celebration";
            return false;
        }
    return true;
}
} // namespace wwf::game
