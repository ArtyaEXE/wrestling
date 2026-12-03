// SELECT.ASM: the selection-screen parent and the pin-time check after a match.
#include "game/high_scores.h"
#include "game/display.h"
#include "game/match_flow.h"
#include "game/background.h"
#include "game/sound_port.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/select_navigation.h"
#include "game/screen_wipe.h"
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, waiting, active, old_players, exit_now;
    uint32_t status, saved_status, game_state, rumble, display_on, speech, fade;
    uint32_t flip, modules, background, matches, tune, tiles, timeout, rr_loss, cursor_count;
    uint32_t cursor, first_cursor, blink, total, round, timers, low_table, scores, entered;
    uint32_t wake_screen, wake_active, wake_final, wake_initials, screen_return, pin_return;
} scene;
native::Probe activeWait("select: main wait: a tick"), finalWait("select: main wait: the final 30 ticks"),
              initialsWait("select: are_we_waiting3: a tick");

int finish(gsp_t *c, uint32_t following)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = following;
    return resume_game_flow(c);
}

int wait_active(gsp_t *c) { return sleep(c, scene.sleep, 1, scene.wake_active); }
int wait_final(gsp_t *c) { return sleep(c, scene.sleep, 1, scene.wake_final); }

int active_wake(gsp_t *c)
{
    native::hit(activeWait);
    const auto remaining = static_cast<int32_t>(rd_word(c, scene.waiting));
    if (remaining > 0) wr_word(c, scene.waiting, remaining - 1);
    if (rd_word(c, scene.active) || rd_word(c, scene.old_players)) return wait_active(c);
    c->r[A8] = 30;
    return wait_final(c);
}

int final_wake(gsp_t *c)
{
    native::hit(finalWait);
    if (rd_word(c, scene.active)) return wait_active(c);
    c->r[A0] = rd_word(c, scene.exit_now);
    if (c->r[A0] || !--c->r[A8]) return finish(c, scene.screen_return);
    return wait_final(c);
}

bool fade(gsp_t *c)
{
    c->r[A11] = 5;
    c->r[A8] = 32;
    return create(c, eq::game::FADE_PID, scene.fade);
}

bool setup_background(gsp_t *c)
{
    wr_long(c, scene.modules, scene.background);
    return call_cpp<update_main_background>(c, {{A0, scene.background}});
}

int start_select(gsp_t *c)
{
    wr_word(c, scene.rumble, 0);
    if (!set_game_display_blank(c, true)) return 1;
    wr_word(c, scene.speech, 0);
    return begin_screen_wipe(c, WipeCaller::select);
}

int select_wiped(gsp_t *c)
{
    wr_word(c, scene.game_state, eq::game::INSELECT);
    wr_word(c, c->r[A13] + eq::mproc::PROCID, eq::game::SELECT_PID);
    if (!fade(c)) return 1;
    wr_word(c, scene.exit_now, 0);
    wr_word(c, scene.flip, 1);
    if (!setup_background(c)) return 1;
    if (!rd_word(c, scene.matches) && !create(c, 0, scene.tune)) return 1;
    if (!create(c, eq::game::CROUTON_PID, scene.tiles) || !call_cpp<start_credit_panel>(c)) return 1;
    wr_word(c, scene.active, rd_word(c, scene.status));
    wr_word(c, scene.timeout, 0);
    c->r[A10] = 0;
    if (rd_word(c, scene.rr_loss)) wr_word(c, scene.cursor_count, 0);
    if (!create(c, eq::game::PCURSOR_PID, scene.cursor)) return 1;
    wr_long(c, scene.first_cursor, c->r[A0]);
    if (!create(c, 0, scene.blink)) return 1;
    c->r[A10] = 1;
    if (!create(c, eq::game::PCURSOR_PID, scene.cursor)) return 1;
    return sleep(c, scene.sleep, 1, scene.wake_screen);
}

int show_select(gsp_t *c)
{
    wr_word(c, scene.display_on, 1);
    c->r[A0] = 1;
    return set_game_display_blank(c, false) ? wait_active(c) : 1;
}

int finish_pin_check(gsp_t *c)
{
    if (rd_word(c, scene.saved_status) == rd_word(c, scene.status)) return finish(c, scene.pin_return);
    wr_word(c, scene.timeout, 0);
    if (!create(c, eq::game::PCURSOR_PID, scene.cursor)) return 1;
    ++c->r[A10];
    wr_word(c, scene.active, rd_word(c, scene.active) | c->r[A10]);
    if (find_other_process(c, eq::game::CLOCK_PID, ~0u)) {
        wr_word(c, c->r[A0] + eq::mproc::PA9, 15 * eq::display::TSEC);
        wr_word(c, scene.old_players, 0);
    }
    return wait_active(c);
}

int wait_pin_check(gsp_t *c, bool resume)
{
    if (select_initials_pending(c, resume)) {
        native::hit(initialsWait);
        return sleep(c, scene.sleep, 1, scene.wake_initials);
    }
    return c->stop ? 1 : finish_pin_check(c);
}

int check_pin(gsp_t *c)
{
    wr_word(c, scene.saved_status, rd_word(c, scene.status));
    if (!rd_word(c, scene.total) || rd_word(c, scene.round) == 3) return finish_pin_check(c);
    if (final_ladder_match(c)) return finish_pin_check(c);
    wr_word(c, scene.game_state, eq::game::INSELECT);
    c->r[A8] = c->r[A10];
    c->r[A1] = c->r[A8];
    get_process_ptr(c);
    c->r[A11] = scene.low_table;
    wr_long(c, c->r[A13] + 0x190, scene.low_table);
    if (!call_cpp<check_score>(c, {{A0, rd_long(c, scene.timers + c->r[A8] * 32)}, {A3, 0}, {A8, scene.scores}})) return 1;
    if (c->z) return finish_pin_check(c);
    const auto player = c->r[A10];
    if (!rd_long(c, scene.entered + player * 48)) {
        if (!call_cpp<send_sound_word>(c, {{A3, 998}})) return 1;
        c->r[A0] = 2;
        { const Frame frame(c); rndrng0(c); }
        if (!call_cpp<send_sound_word>(c, {{A3, c->r[A0] + 15}}) || !fade(c)) return 1;
        return begin_screen_wipe(c, WipeCaller::pin_time);
    }
    if (!qualify_pin_time(c)) return 1;
    return wait_pin_check(c, false);
}
int pin_screen_wiped(gsp_t *c)
{
    const auto player = c->r[A10];
    wr_word(c, scene.flip, 1);
    if (!call_cpp<start_credit_panel>(c, {{A0, 1}}) || !setup_background(c)) return 1;
    wr_word(c, scene.timeout, 0);
    if (!create(c, eq::game::CROUTON_PID, scene.tiles)) return 1;
    c->r[A10] = !player;
    if (!call_cpp<create_process>(c, {{A1, eq::game::PCURSOR_PID}, {A7, scene.cursor}}, 2)) return 1;
    c->r[A10] = player;
    if (!qualify_pin_time(c)) return 1;
    return wait_pin_check(c, false);
}
} // namespace

int start_match_selection(gsp_t *c, bool buyin)
{
    if (buyin) wr_word(c,scene.game_state,eq::game::INWAITCONT);
    return start_select(c);
}

int check_match_pin_time(gsp_t *c) { return check_pin(c); }

bool register_selection_wait(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_tables(s);
    bind_background_scene(s);
    bind_credit_panel(s);
    bind_sound_port(s);
    bind_ladder_match(s);
    bind_process_lists(s);
    scene = {s("PRCSLP"), s("are_we_waiting_f"), s("active_flag"), s("OLD_PSTATUS"),
             s("blow_out"), s("PSTATUS"), s("TEMP_PSTATUS"), s("GAMSTATE"), s("royal_rumble"), s("DISPLAYON"), s("SPEECH_STARTED"), s("FADE_MASTER_VOL"),
             s("dpageflip"), s("BAKMODS"), s("__blk199#plyrsel_mod"), s("match_cnt"), s("wmania_tune"),
             s("display_croutons"), s("time_out"), s("rr_loss"), s("cursor_procs"), s("player_cursor"),
             s("kp_p1cursor"), s("blink_rndper"), s("total_matches"), s("current_round"), s("MATCH_TIMERS"),
             s("FIND_LOW_TABLE_LEVEL"), s("PIN_SPEED_TAB"), s("entered_inits"),
             s("SELECT::__blk199.not_rr.wake"), s("SELECT::waitloop.wake"), s("SELECT::__blk199.final_waitloop.wake"),
             s("SELECT::are_we_waiting3.wake"), s("display_croutons"), s("calc_match_time_1")};
    bind_screen_wipe(s, WipeCaller::select, "select_screen", "SELECT::select_screen.after_wipeout", select_wiped);
    bind_screen_wipe(s, WipeCaller::pin_time, "pin_speed_in_case", "SELECT::pin_speed_in_case.after_wipeout", pin_screen_wiped);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("select_screen"), start_select}, {s("buyin_select"), [](gsp_t *c) { return start_match_selection(c,true); }}, {s("pin_speed_in_case"), check_pin}, {scene.wake_initials, [](gsp_t *c){ return wait_pin_check(c, true); }},
        {scene.wake_screen, show_select}, {scene.wake_active, active_wake}, {scene.wake_final, final_wake}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries) {
        if (!gsp_native_register_entry(address, fn, "select: screen or pin check")) {
            error = "cannot register selection screen";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
