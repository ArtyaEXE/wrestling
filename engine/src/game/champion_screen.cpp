// SELECT.ASM GAME_BEATEN: initials and score tables following the last match.
#include "game/match_flow.h"
#include "game/background.h"
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/progress_ladder.h"
#include "game/high_scores.h"
#include "game/select_navigation.h"
#include "game/mproc.h"
#include "game/screen_wipe.h"
#include "game/sound_port.h"
#include <algorithm>
#include "xlat/eq.h"

namespace wwf::game
{
namespace
{
namespace G = eq::game;
namespace A = eq::audit;
struct {
    uint32_t entry, state, fade, flip, bg;
    uint32_t select_bg, score_bg, timeout, tiles, rumble, status, entered;
    uint32_t cursor, timers, which, or_table, low, tag, world;
    uint32_t inter, belt, input, special, timed, cycle, cycle1;
    uint32_t cycle2, bad_audit, sleep, solo_wait, team_wait, int_end, world_end;
    uint32_t team_end, next_int, next_world, next_team, score_int, score_world, score_team;
    uint32_t solo_submit, tag_first, tag_second;
} champ;
native::Probe team_entry("champion screen: tag team initials"), solo_entry("champion screen: singles initials");

bool submit_score(gsp_t *c, bool team)
{
    auto &r = c->r;
    const auto player = r[A10];
    if (!team) {
        auto character = rd_word(c, champ.which + player * 16);
        if (character == 8) --character;
        r[A9] = rd_long(c, champ.or_table + character * 32);
    }
    r[A1] = champ.entered + player * 48;
    wr_long(c, r[A1], 0);
    r[A1] += 32;
    gsp_wr(c, r[A1], 8, 0);
    r[A11] = champ.low;
    const bool world = rd_word(c, champ.belt) != 0;
    r[A5] = team ? champ.tag : (world ? champ.world : champ.inter);
    r[A3] = team ? A::AUD_TAG : (world ? A::AUD_BEATEN : A::AUD_INTER);
    r[A10] = champ.input;
    r[A7] = team ? champ.timed : champ.special;
    if (!create_score_input(c)) return false;
    c->pc = rd_long(c, r[A12]);
    r[A12] += 32;
    r[A7] = champ.cycle; // First symbol following HSTD's common RETP.
    return true;
}

bool submit_and_return(gsp_t *c, bool team, uint32_t parent)
{
    push_process_return(c, parent);
    return submit_score(c, team);
}

bool backdrop(gsp_t *c, uint32_t background)
{
    c->r[A0] = background;
    wr_long(c, champ.bg, background);
    return call_cpp<update_main_background>(c);
}

int show_solo_scores(gsp_t *c)
{
    wr_word(c, champ.flip, 1);
    if (!backdrop(c, champ.score_bg)) return 1;
    const bool world = rd_word(c, champ.belt) != 0;
    c->r[A0] = world ? A::AUD_BEATEN : A::AUD_INTER;
    c->r[A1] = read_game_counter(c, c->r[A0], champ.bad_audit);
    c->r[A1] = std::clamp(static_cast<int32_t>(c->r[A1] - 1), 1, 48);
    c->r[A5] = c->r[A1];
    if (!show_score_page(c, world ? ScoreTable::world : ScoreTable::intercontinental,
                         world ? champ.score_world : champ.score_int))
        return 1;
    if (world && (!call(c, champ.cycle1) || !call(c, champ.cycle2))) return 1;
    return sleep(c, champ.sleep, 7 * eq::display::TSEC, world ? champ.world_end : champ.int_end);
}

int show_team_scores(gsp_t *c)
{
    wr_word(c, champ.flip, 1);
    if (!backdrop(c, champ.score_bg) || !show_score_page(c, ScoreTable::tag, champ.score_team) ||
        !call(c, champ.cycle1) || !call(c, champ.cycle2))
        return 1;
    return sleep(c, champ.sleep, 7 * eq::display::TSEC, champ.team_end);
}

int check_solo(gsp_t *c)
{
    if (!find_other_process(c, G::HI_INPUT_PID + c->r[A10], ~0u))
        return begin_screen_wipe(c, WipeCaller::champion_solo);
    return sleep(c, champ.sleep, 1, champ.solo_wait);
}

int wait_solo(gsp_t *c)
{
    if (!find_other_process(c, G::CYCPID, ~0u)) {
        if (!find_other_process(c, G::HI_INPUT_PID + c->r[A10], ~0u))
            return begin_screen_wipe(c, WipeCaller::champion_solo);
        for (auto reg : {A8, A9, A10})
            gsp_push(c, c->r[reg]);
        if (!call_cpp<cycle_colours>(c)) return 1;
        for (auto reg : {A10, A9, A8})
            c->r[reg] = gsp_pop(c);
    }
    return check_solo(c);
}

int wait_team(gsp_t *c)
{
    if (!find_other_process(c, G::CYCPID, ~0u) && !call_cpp<cycle_colours>(c)) return 1;
    if (find_other_process(c, G::HI_INPUT_PID, ~0u) || find_other_process(c, G::HI_INPUT_PID + 1, ~0u))
        return sleep(c, champ.sleep, 1, champ.team_wait);
    if (eq::sys::RR_AWARD && rd_word(c, champ.rumble)) return return_to_match_flow(c, champ.next_team);
    return begin_screen_wipe(c, WipeCaller::champion_team);
}

int enter_initials(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 1;
    wr_word(c, champ.flip, 1);
    if (!call_cpp<start_credit_panel>(c) || !backdrop(c, champ.select_bg)) return 1;
    wr_word(c, champ.timeout, 0);
    if (!create(c, G::CROUTON_PID, champ.tiles)) return 1;
    r[A10] = rd_word(c, champ.rumble);
    if (r[A10]) {
        native::hit(team_entry);
        r[A9] = rd_long(c, champ.timers);
        if (static_cast<int32_t>(r[A9]) <= 0) {
            r[A9] = rd_long(c, champ.timers + 32);
            if (!r[A9]) r[A9] = 12340;
        }
        for (unsigned i = 0; i < 3; ++i)
            wr_long(c, champ.entered + i * 32, 0);
        for (unsigned side = 0; side < 2; ++side) {
            r[A8] = r[A10] = side;
            if (!submit_and_return(c, true, side ? champ.tag_second : champ.tag_first)) return 1;
        }
        return sleep(c, champ.sleep, 1, champ.team_wait);
    }
    native::hit(solo_entry);
    r[A10] = rd_word(c, champ.status) >> 1;
    r[A8] = r[A10];
    r[A1] = champ.entered + r[A10] * 48;
    wr_long(c, r[A1], 0);
    r[A1] += 32;
    r[A2] = 0;
    wr_word(c, r[A1], 0);
    save_register(c, r[A10]);
    r[A10] = !r[A10];
    if (!create(c, G::PCURSOR_PID, champ.cursor)) return 1;
    r[A10] = restore_register(c);
    save_register(c, r[A10]);
    if (!submit_and_return(c, false, champ.solo_submit)) return 1;
    r[A10] = restore_register(c);
    return check_solo(c);
}
} // namespace

int start_champion_screen(gsp_t *c)
{
    if (!call_cpp<init_ladder_table>(c)) return 1;
    c->r[A0] = G::INPARTY;
    wr_word(c, champ.state, c->r[A0]);
    if (!call_cpp<send_sound_word>(c, {{A3, 998}})) return 1;
    c->r[A0] = 2;
    {
        Frame f(c);
        rndrng0(c);
    }
    if (!call_cpp<send_sound_word>(c, {{A3, c->r[A0] + 15}})) return 1;
    c->r[A11] = 5;
    c->r[A8] = 32;
    if (!create(c, G::FADE_PID, champ.fade)) return 1;
    return begin_screen_wipe(c, WipeCaller::champion_intro);
}

bool register_champion_screen(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_tables(s);
    champ = {s("GAME_BEATEN"),
             s("GAMSTATE"),
             s("FADE_MASTER_VOL"),
             s("dpageflip"),
             s("BAKMODS"),
             s("__blk199#plyrsel_mod"),
             s("SELECT::hstd_mod"),
             s("time_out"),
             s("display_croutons"),
             s("royal_rumble"),
             s("PSTATUS"),
             s("entered_inits"),
             s("player_cursor"),
             s("MATCH_TIMERS"),
             s("which_player"),
             s("WHICH_TO_OR"),
             s("FIND_LOW_TABLE_LEVEL"),
             s("TAG_TAB"),
             s("BEATEN_TAB"),
             s("INTER_TAB"),
             s("belt_type"),
             s("enter_initials_beaten"),
             s("SPECIAL_ENTRY"),
             s("do_entry_time"),
             s("do_that_cycle"),
             s("hscore_colcyc"),
             s("hscore_colcyc2"),
             s("BAD_AUD"),
             s("PRCSLP"),
             s("SELECT::are_we_waiting4.wake"),
             s("SELECT::are_we_waiting5.wake"),
             s("SELECT::NO_PROBLEM2.wake"),
             s("SELECT::DISPLAY_RIGHT_TABLE.wake"),
             s("SELECT::no_need_for_inputc.wake"),
             s("DISPLAY_RIGHT_TABLE"),
             s("WE_PLAYED_A_TAG_TEAM"),
             s("SELECT::hstd_mod"),
             s("SELECT::NO_PROBLEM2.after_print_inter"),
             s("SELECT::DISPLAY_RIGHT_TABLE.after_print_beaten"),
             s("SELECT::no_need_for_inputc.after_print_tag"),
             s("SELECT::which_playr_set.after_do_beaten_game"),
             s("SELECT::__blk199#time_ok.after_do_tag_game.1"),
             s("SELECT::__blk199#time_ok.after_do_tag_game.2")};
    bind_screen_wipe(s, WipeCaller::champion_intro, "GAME_BEATEN", "SELECT::GAME_BEATEN.after_wipeout", enter_initials);
    bind_screen_wipe(s, WipeCaller::champion_solo, "GAME_BEATEN", "SELECT::no_need_for_inputb.after_wipeout",
                     show_solo_scores);
    bind_screen_wipe(s, WipeCaller::champion_team, "GAME_BEATEN", "SELECT::no_need_for_inputc.after_wipeout",
                     show_team_scores);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {champ.entry, start_champion_screen},
        {s("DO_TAG_GAME"),
         [](gsp_t *c) {
             submit_score(c, true);
             return 1;
         }},
        {s("DO_BEATEN_GAME"),
         [](gsp_t *c) {
             submit_score(c, false);
             return 1;
         }},
        {champ.solo_wait, wait_solo},
        {champ.team_wait, wait_team},
        {champ.int_end, [](gsp_t *c) { return return_to_match_flow(c, champ.next_int); }},
        {champ.world_end, [](gsp_t *c) { return return_to_match_flow(c, champ.next_world); }},
        {champ.team_end, [](gsp_t *c) { return return_to_match_flow(c, champ.next_team); }}};
    if (!error.empty()) return false;
    for (auto [pc, fn] : entries)
        if (!gsp_native_register_entry(pc, fn, "SELECT: champion screen")) {
            error = "cannot register champion screen";
            return false;
        }
    return true;
}
} // namespace wwf::game
