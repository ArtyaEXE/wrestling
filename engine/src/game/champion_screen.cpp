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
#include "game/native_entries.h"
#include "game/execution.h"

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
    uint32_t inter, belt, input, special, timed, cycle;
    uint32_t bad_audit, sleep, solo_wait, team_wait, int_end, world_end;
    uint32_t team_end, next_int, next_world, next_team, score_int, score_world, score_team;
    uint32_t solo_submit, tag_first, tag_second;
} champ;
native::Probe team_entry("champion screen: tag team initials"), solo_entry("champion screen: singles initials"),
    direct_score("champion screen: continued directly after creating initials task"),
    full_pool_score("champion screen: direct return with full process pool");

bool submit_score(gsp_t *c, bool team, uint32_t player, uint32_t input_player, uint32_t score)
{
    if (!team) {
        auto character = rd_word(c, champ.which + player * 16);
        if (character == 8) --character;
        score = rd_long(c, champ.or_table + character * 32);
    }
    const auto entered = champ.entered + player * 48;
    wr_long(c, entered, 0);
    write_raw(c, entered + 32, 8, 0);
    const bool world = rd_word(c, champ.belt) != 0;
    return create_score_input(c, {input_player, score, team ? champ.tag : (world ? champ.world : champ.inter),
        team ? A::AUD_TAG : (world ? A::AUD_BEATEN : A::AUD_INTER),
        team ? champ.timed : champ.special, champ.input, champ.low});
}

bool submit_from_legacy_entry(gsp_t *c, bool team)
{
    if (!submit_score(c, team, c->r[A10], c->r[A8], c->r[A9])) return false;
    set_program_counter(c, rd_long(c, c->r[A12]));
    c->r[A12] += 32;
    c->r[A7] = champ.cycle;
    return true;
}

bool submit_and_continue(gsp_t *c, bool team, uint32_t parent, uint32_t player, uint32_t score)
{
    if (owns_process_frame(c) && can_create_process(c, team ? champ.timed : champ.special)) {
        if (!submit_score(c, team, player, player, score)) return false;
        native::hit(direct_score);
        set_program_counter(c, parent);
        c->r[A7] = champ.cycle;
        return true;
    }
    if (!translated_modules()) {
        // Allocation diagnostics expect the same frame depth and register operands as JSRP.
        c->r[A7] = gsp_add(c, parent - 0x60, 0x60, 0);
        c->r[A12] -= c->fs[1];
        if (!submit_score(c, team, c->r[A10], c->r[A8], c->r[A9])) return false;
        c->r[A12] += c->fs[1];
        set_program_counter(c, parent);
        c->r[A7] = champ.cycle;
        native::hit(full_pool_score);
        return true;
    }
    push_process_return(c, parent);
    return submit_from_legacy_entry(c, team);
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
    if (world && (!call_cpp<colour_cycle_blue>(c) || !call_cpp<colour_cycle_ruby>(c))) return 1;
    return sleep(c, champ.sleep, 7 * eq::display::TSEC, world ? champ.world_end : champ.int_end);
}

int show_team_scores(gsp_t *c)
{
    wr_word(c, champ.flip, 1);
    if (!backdrop(c, champ.score_bg) || !show_score_page(c, ScoreTable::tag, champ.score_team) ||
        !call_cpp<colour_cycle_blue>(c) || !call_cpp<colour_cycle_ruby>(c))
        return 1;
    return sleep(c, champ.sleep, 7 * eq::display::TSEC, champ.team_end);
}

int check_solo(gsp_t *c, uint32_t player)
{
    if (!find_other_process(c, G::HI_INPUT_PID + player, ~0u))
        return begin_screen_wipe(c, WipeCaller::champion_solo);
    return sleep(c, champ.sleep, 1, champ.solo_wait);
}

int wait_solo(gsp_t *c)
{
    const auto player = c->running_slice == GSP_DIRECT_TASK ?
        rd_long(c, Process(c).base + eq::mproc::PA10) : c->r[A10];
    if (!find_other_process(c, G::CYCPID, ~0u)) {
        if (!find_other_process(c, G::HI_INPUT_PID + player, ~0u))
            return begin_screen_wipe(c, WipeCaller::champion_solo);
        for (auto reg : {A8, A9, A10})
            push_word(c, c->r[reg]);
        if (!call_cpp<cycle_colours>(c)) return 1;
        for (auto reg : {A10, A9, A8})
            c->r[reg] = pop_word(c);
    }
    return check_solo(c, player);
}

int wait_team(gsp_t *c)
{
    if (!find_other_process(c, G::CYCPID, ~0u) && !call_cpp<cycle_colours>(c)) return 1;
    if (find_other_process(c, G::HI_INPUT_PID, ~0u) || find_other_process(c, G::HI_INPUT_PID + 1, ~0u))
        return sleep(c, champ.sleep, 1, champ.team_wait);
    if (eq::sys::RR_AWARD && rd_word(c, champ.rumble)) return finish_champion_screen(c, champ.next_team);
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
        auto time = rd_long(c, champ.timers);
        if (static_cast<int32_t>(time) <= 0) {
            time = rd_long(c, champ.timers + 32);
            if (!time) time = 12340;
        }
        r[A9] = time;
        for (unsigned i = 0; i < 3; ++i)
            wr_long(c, champ.entered + i * 32, 0);
        for (unsigned side = 0; side < 2; ++side) {
            r[A8] = r[A10] = side;
            if (!submit_and_continue(c, true, side ? champ.tag_second : champ.tag_first, side, time)) return 1;
        }
        return sleep(c, champ.sleep, 1, champ.team_wait);
    }
    native::hit(solo_entry);
    const auto player = rd_word(c, champ.status) >> 1;
    r[A10] = player;
    r[A8] = player;
    r[A1] = champ.entered + player * 48;
    wr_long(c, r[A1], 0);
    r[A1] += 32;
    r[A2] = 0;
    wr_word(c, r[A1], 0);
    const bool direct_cursor = owns_process_frame(c) && can_create_process(c, champ.cursor);
    if (!direct_cursor) save_register(c, player);
    if (!create(c, G::PCURSOR_PID, champ.cursor, !player)) return 1;
    r[A10] = direct_cursor ? player : restore_register(c);
    if (direct_cursor) set_result_flags(c, player);

    const auto score_player = r[A10];
    const bool direct_initials = owns_process_frame(c) && can_create_process(c, champ.special);
    if (!direct_initials) save_register(c, score_player);
    if (!submit_and_continue(c, false, champ.solo_submit, score_player, 0)) return 1;
    r[A10] = direct_initials ? score_player : restore_register(c);
    if (direct_initials) set_result_flags(c, score_player);
    return check_solo(c, r[A10]);
}
} // namespace

int start_champion_screen(gsp_t *c)
{
    if (!call_cpp<init_ladder_table>(c)) return 1;
    c->r[A0] = G::INPARTY;
    wr_word(c, champ.state, c->r[A0]);
    if (!call_sound_word(c, 998)) return 1;
    c->r[A0] = 2;
    draw_zero_to(c, c->r[A0]);
    if (!call_sound_word(c, c->r[A0] + 15)) return 1;
    c->r[A11] = 5;
    c->r[A8] = 32;
    if (!create(c, G::FADE_PID, champ.fade)) return 1;
    return begin_screen_wipe(c, WipeCaller::champion_intro);
}

bool register_champion_screen(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_score_tables(s);
    bind_score_rows(s);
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
             submit_from_legacy_entry(c, true);
             return 1;
         }},
        {s("DO_BEATEN_GAME"),
         [](gsp_t *c) {
             submit_from_legacy_entry(c, false);
             return 1;
         }},
        {champ.solo_wait, wait_solo},
        {champ.team_wait, wait_team},
        {champ.int_end, [](gsp_t *c) { return finish_champion_screen(c, champ.next_int); }},
        {champ.world_end, [](gsp_t *c) { return finish_champion_screen(c, champ.next_world); }},
        {champ.team_end, [](gsp_t *c) { return finish_champion_screen(c, champ.next_team); }}};
    if (!error.empty()) return false;
    for (auto [pc, fn] : entries)
        if (!register_native_entry(pc, fn, "SELECT: champion screen")) {
            error = "cannot register champion screen";
            return false;
        }
    return true;
}
} // namespace wwf::game
