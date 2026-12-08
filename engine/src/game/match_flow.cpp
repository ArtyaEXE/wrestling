// WRESTLE.ASM and SELECT.ASM: the game process and its screen continuations.
#include "game/match_flow.h"
#include "game/private_coop.h"
#include "game/cmos.h"
#include "game/progress_ladder.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/screen_wipe.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game
{
namespace
{
namespace G = eq::game;
struct {
    uint32_t entry, pregame, status, count, num, total_time, starts;
    uint32_t winner, state, pin, opts, rnd1, rnd2, finishing;
    uint32_t round, ticks, started, bad_audit, howard, wait;
    uint32_t rumble, old, current, wins1, wins2, old1, old2;
    uint32_t image, entered, loss, over, beaten, question, ask;
    uint32_t pregame_end, select_done, pregame_done, bout_done, pin_done;
    uint32_t buyin_done, damage_done, rumble_fire, rumble_title, rumble_buyin, title_fire, title_story;
    uint32_t title_award, credits_done, question_two, question_one, door_done, lines_done;
} flow;
native::Probe cpu_win("match result: CPU advances to buy-in"), keep_playing("match result: human continues"),
    rumble_win("Royal Rumble: human win"), rumble_lose("Royal Rumble: both players lost"),
    title("game flow: final ladder celebration"), pregame_loaded("pregame: restored return from snapshot"),
    selection_loaded("match selection: restored return from snapshot"),
    ending_loaded("match ending: restored return from snapshot"),
    pin_returned("match flow: returned from pin-time check"),
    rumble_returned("match flow: returned from Royal Rumble Continue");

bool wait_for_screen(gsp_t *c, MatchFlowExit exit)
{
    const auto parent = legacy_match_flow_return(exit);
    if (translated_modules()) {
        push_process_return(c, parent);
        return true;
    }
    if (!reserve_match_flow(c, Process(c).base, exit)) return false;
    set_result_flags(c, c->r[A7] = parent);
    c->c = 0;
    return true;
}

int enter_screen(gsp_t *c, MatchFlowExit exit, gsp_native_fn screen)
{
    return wait_for_screen(c, exit) ? screen(c) : 1;
}

int two_player_panels(gsp_t *c) { return move_ladder_doors(c, {PanelExit::selection_doors_closed}); }
int one_player_panels(gsp_t *c)
{
    c->r[A8] = 10;
    c->r[A9] = 2;
    return move_screen_lines(c, {PanelExit::selection_lines_closed});
}

int pregame_show(gsp_t *c)
{
    if (rd_word(c, flow.status) == 3) {
        if (eq::sys::RR_AWARD && rd_word(c, flow.rumble)) {
            wr_word(c, flow.rumble, 0);
            return two_player_panels(c);
        }
        wr_word(c, flow.question, 1);
        return start_belt_prompt(c, MatchPromptExit::mode);
    }
    if (!rd_word(c, flow.ask)) return one_player_panels(c);
    wr_word(c, flow.question, 0);
    return start_belt_prompt(c, MatchPromptExit::belt);
}

int celebrate_title(gsp_t *c)
{
    native::hit(title);
    wr_word(c, flow.state, G::INPARTY);
    c->r[A1] = rd_word(c, flow.total_time);
    add_game_counter(c, eq::audit::AUD_CREDLEN, c->r[A1], flow.bad_audit);
    increment_game_counter(c, eq::audit::AUD_CREDLENNUM, flow.bad_audit);
    wr_word(c, flow.total_time, 0);
    wr_word(c, flow.starts, 0);
    if (!create(c, G::SET_IMAGES_PID, flow.image)) return 1;
    save_process_registers(c, {A0});
    return enter_screen(c, MatchFlowExit::title_fireworks, start_fireworks);
}

bool ladder_ended(gsp_t *c)
{
    if (owns_process_frame(c)) return final_ladder_match(read_ladder_position(c));
    return final_ladder_match(c);
}

int prepare_next_bout(gsp_t *c)
{
    wr_word(c, flow.winner, 0);
    wr_word(c, flow.state, G::INPREGAME);
    set_process_id(c, c->r[A13], G::PREGAME_PID);
    wr_word(c, flow.count, rd_word(c, flow.count) + 1);
    if (rd_word(c, flow.status) != 3 && ladder_ended(c)) return celebrate_title(c);
    c->r[A14] = 1;
    wr_word(c, flow.opts, 1);
    if (!wait_for_screen(c, MatchFlowExit::pregame)) return 1;
    if (private_coop) {
        // The private lobby plays Royal Rumble; after the transition it takes the same
        // panel-closing continuation as the mode answer (no mode prompt).
        wr_word(c, flow.question, 1);
        wr_word(c, flow.rumble, 1);
        increment_game_counter(c, eq::audit::AUD_ROYALRUM, flow.bad_audit);
        return two_player_panels(c);
    }
    return pregame_show(c);
}

int fight(gsp_t *c)
{
    wr_word(c, flow.state, G::INGAME);
    set_process_id(c, c->r[A13], G::GAME_PID);
    for (auto address : {flow.rnd1, flow.rnd2, flow.finishing})
        wr_word(c, address, 0);
    wr_word(c, flow.round, 1);
    c->r[A14] = rd_long(c, flow.ticks);
    wr_long(c, flow.started, c->r[A14]);
    return enter_screen(c, MatchFlowExit::bout, start_match_bout);
}

int finish_bout(gsp_t *c)
{
    increment_game_counter(c, eq::audit::AUD_TOTALGAMES, flow.bad_audit);
    wr_word(c, flow.howard, 0);
    wr_word(c, flow.wait, 60);
    if (rd_word(c, flow.rumble)) {
        if (!create(c, G::SET_IMAGES_PID, flow.image)) return 1;
        save_process_registers(c, {A0});
        return enter_screen(c, MatchFlowExit::damage_summary, show_match_damage);
    }
    const auto status = rd_word(c, flow.status), winner = rd_word(c, flow.winner);
    if (!(status & ~winner)) {
        native::hit(keep_playing);
        c->r[A10] = gsp_sub(c, winner, 1, 0);
        return wait_for_screen(c, MatchFlowExit::pin_time) ? check_match_pin_time(c) : 1;
    }
    if (!call_cpp<loser_voice>(c)) return 1;
    wr_word(c, flow.old, status);
    if (!(status & winner)) {
        native::hit(cpu_win);
        wr_word(c, flow.winner, 0);
        wr_long(c, flow.current, rd_long(c, flow.current) - 32);
    }
    wr_word(c, flow.status, rd_word(c, flow.winner));
    if (ladder_ended(c)) return celebrate_title(c);
    return wait_for_screen(c, MatchFlowExit::buyin) ? start_match_selection(c, true) : 1;
}

int rumble_loss(gsp_t *c)
{
    wr_word(c, flow.status, 0);
    wr_word(c, flow.old, 3);
    wr_word(c, flow.loss, 3);
    return wait_for_screen(c, MatchFlowExit::rumble_buyin) ? start_match_selection(c, true) : 1;
}

int finish_rumble(gsp_t *c)
{
    wr_word(c, flow.old, 1);
    const auto wins = rd_word(c, flow.wins1);
    for (auto address : {flow.wins1, flow.wins2, flow.old1, flow.old2})
        wr_word(c, address, 0);
    if (!wins) {
        native::hit(rumble_lose);
        return rumble_loss(c);
    }
    native::hit(rumble_win);
    wr_word(c, flow.state, G::INPARTY);
    return enter_screen(c, MatchFlowExit::rumble_fireworks, start_fireworks);
}

int resume_after_fireworks(gsp_t *c, bool rumble)
{
    restore_process_registers(c, {A0});
    if (!call_cpp<remove_process>(c)) return 1;
    if (rumble) {
        increment_game_counter(c, eq::audit::AUD_RRWINS, flow.bad_audit);
        if (private_coop) {
            // The lobby watches for the game over and starts the rematch in the same room.
            set_program_counter(c, flow.over);
            return start_game_over(c);
        }
        return enter_screen(c, MatchFlowExit::rumble_award, start_champion_screen);
    }
    const bool world_final = owns_process_frame(c) ? eight_on_one(read_ladder_position(c)) : eight_on_one(c);
    if (world_final) return enter_screen(c, MatchFlowExit::winner_story, start_winner_story);
    return enter_screen(c, MatchFlowExit::title_award, start_champion_screen);
}

int resume_screen_exit(gsp_t *c, MatchFlowExit exit)
{
    switch (exit) {
    case MatchFlowExit::first_selection:
        wr_word(c, flow.pin, 0);
        return prepare_next_bout(c);
    case MatchFlowExit::buyin:
        wr_word(c, rd_word(c, flow.winner) == 1 ? flow.wins2 : flow.wins1, 0);
        return prepare_next_bout(c);
    case MatchFlowExit::rumble_buyin:
        native::hit(rumble_returned);
        wr_word(c, flow.loss, 0);
        wr_word(c, flow.rumble, 0);
        if (rd_word(c, flow.status)) return prepare_next_bout(c);
        set_program_counter(c, flow.over);
        return start_game_over(c);
    case MatchFlowExit::pin_time:
        native::hit(pin_returned);
        return prepare_next_bout(c);
    case MatchFlowExit::pregame:
        return fight(c);
    case MatchFlowExit::bout:
        return finish_bout(c);
    case MatchFlowExit::damage_summary:
        return finish_rumble(c);
    case MatchFlowExit::rumble_fireworks:
        return resume_after_fireworks(c, true);
    case MatchFlowExit::title_fireworks:
        return resume_after_fireworks(c, false);
    case MatchFlowExit::winner_story:
        return enter_screen(c, MatchFlowExit::title_award, start_champion_screen);
    case MatchFlowExit::rumble_award:
        if (!eq::sys::RR_AWARD) return rumble_loss(c);
        for (unsigned i = 0; i < 3; ++i)
            wr_long(c, flow.entered + i * 32, 0);
        return prepare_next_bout(c);
    case MatchFlowExit::title_award:
        return enter_screen(c, MatchFlowExit::credits, start_ending_credits);
    case MatchFlowExit::credits:
        set_program_counter(c, flow.beaten);
        return finish_championship(c);
    case MatchFlowExit::count:
        break;
    }
    return invalid_presentation(c);
}

int finish_screen(gsp_t *c, uint32_t following, std::initializer_list<MatchFlowExit> allowed)
{
    if (translated_modules()) return return_to_match_flow(c, following);
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    std::optional<MatchFlowExit> exit;
    if (const auto &pending = slot->match_flow) {
        if (pending->stack != c->r[A12]) return invalid_presentation(c);
        for (const auto candidate : allowed)
            if (candidate == pending->exit) exit = candidate;
        if (!exit) return invalid_presentation(c);
        slot->match_flow.reset();
    } else {
        const auto words = read_presentation_words(c, owner, 1);
        if (!words) return invalid_presentation(c);
        for (const auto candidate : allowed)
            if (legacy_match_flow_return(candidate) == (*words)[0]) exit = candidate;
        if (!exit) return invalid_presentation(c);
        if (*exit == MatchFlowExit::pregame) native::hit(pregame_loaded);
        else if (*exit < MatchFlowExit::pregame) native::hit(selection_loaded);
        else native::hit(ending_loaded);
    }
    c->r[A12] += 32;
    c->r[A7] = following;
    return resume_screen_exit(c, *exit);
}

} // namespace

// The way out of the pregame prompt that skips the ladder screen: the normal pair presentation (the two fighters'
// panels close the doors) and then the match. Training uses it (one opponent, no ladder); the championships keep
// their ladder screens.
int close_pregame_to_match(gsp_t *c) { return two_player_panels(c); }

int start_game_flow(gsp_t *c)
{
    wr_word(c, flow.num, 1);
    return wait_for_screen(c, MatchFlowExit::first_selection) ? start_match_selection(c, false) : 1;
}

int finish_pregame_wipe(gsp_t *c)
{
    // PUT_UP_PROGRESS tail-calls the native ladder scroll, which returns directly to the game.
    return start_progress_page(c);
}

int finish_selected_lines(gsp_t *c) { return begin_match_wipe(c, true); }
int finish_selected_doors(gsp_t *c) { return finish_pregame(c, flow.pregame_end); }

uint32_t legacy_match_flow_return(MatchFlowExit exit)
{
    switch (exit) {
    case MatchFlowExit::first_selection: return flow.select_done;
    case MatchFlowExit::buyin: return flow.buyin_done;
    case MatchFlowExit::rumble_buyin: return flow.rumble_buyin;
    case MatchFlowExit::pin_time: return flow.pin_done;
    case MatchFlowExit::pregame: return flow.pregame_done;
    case MatchFlowExit::bout: return flow.bout_done;
    case MatchFlowExit::damage_summary: return flow.damage_done;
    case MatchFlowExit::rumble_fireworks: return flow.rumble_fire;
    case MatchFlowExit::title_fireworks: return flow.title_fire;
    case MatchFlowExit::winner_story: return flow.title_story;
    case MatchFlowExit::rumble_award: return flow.rumble_title;
    case MatchFlowExit::title_award: return flow.title_award;
    case MatchFlowExit::credits: return flow.credits_done;
    case MatchFlowExit::count: break;
    }
    return 0;
}

int finish_match_selection(gsp_t *c, uint32_t following_pc)
{
    // A challenger who joins during the pin-time check uses the same selection wait.
    return finish_screen(c, following_pc, {MatchFlowExit::first_selection, MatchFlowExit::buyin,
                                          MatchFlowExit::rumble_buyin, MatchFlowExit::pin_time});
}

int finish_match_pin_time(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::pin_time});
}

int finish_pregame(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::pregame});
}

int finish_match_bout(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::bout});
}

int finish_damage_summary(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::damage_summary});
}

int finish_fireworks(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::rumble_fireworks, MatchFlowExit::title_fireworks});
}

int finish_winner_story(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::winner_story});
}

int finish_champion_screen(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::rumble_award, MatchFlowExit::title_award});
}

int finish_ending_credits(gsp_t *c, uint32_t following_pc)
{
    return finish_screen(c, following_pc, {MatchFlowExit::credits});
}

int finish_belt_prompt(gsp_t *c, MatchPromptExit exit)
{
    if (exit == MatchPromptExit::mode) return two_player_panels(c);
    if (!call_cpp<init_ladder_table>(c)) return 1;
    c->r[A8] = 0;
    wr_word(c, flow.ask, 0);
    return one_player_panels(c);
}

int resume_game_flow(gsp_t *c)
{
    const auto pc = program_counter(c);
    if (flow.pregame && find_native(flow.pregame)) {
        if (pc == flow.question_two) return finish_belt_prompt(c, MatchPromptExit::mode);
        if (pc == flow.question_one) return finish_belt_prompt(c, MatchPromptExit::belt);
        if (pc == flow.door_done) return finish_selected_doors(c);
        if (pc == flow.lines_done) return finish_selected_lines(c);
    }
    if (!flow.entry || !find_native(flow.entry)) return 1;
    for (unsigned index = 0; index < static_cast<unsigned>(MatchFlowExit::count); ++index) {
        const auto exit = static_cast<MatchFlowExit>(index);
        if (pc == legacy_match_flow_return(exit)) return resume_screen_exit(c, exit);
    }
    return 1;
}

bool register_game_flow(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_ladder_table(s);
    flow = {s("game_loop"),
            s("pregame_show"),
            s("PSTATUS"),
            s("match_cnt"),
            s("NUM_OPPS"),
            s("THIS_GAME_TIME"),
            s("PSTARTS"),
            s("match_winner"),
            s("GAMSTATE"),
            s("no_pin_check"),
            s("do_show_options"),
            s("p1rounds"),
            s("p2rounds"),
            s("in_finish_move"),
            s("current_round"),
            s("PCNT"),
            s("match_start_time"),
            s("BAD_AUD"),
            s("DONE_HOWARD"),
            s("are_we_waiting_f"),
            s("royal_rumble"),
            s("OLD_PSTATUS"),
            s("CURRENT_LADDER"),
            s("p1winstreak"),
            s("p2winstreak"),
            s("p1oldwinstreak"),
            s("p2oldwinstreak"),
            s("DO_SET_IMAGES"),
            s("entered_inits"),
            s("rr_loss"),
            s("do_game_over"),
            s("THIS_GAME_IS_BEATEN"),
            s("question_type"),
            s("belt_ask"),
            s("__blk361#oneplyrgm"),
            s("WRESTLE::game_loop.after_select_screen"),
            s("WRESTLE::NOT_FINISHED_GAME.after_pregame_show"),
            s("WRESTLE::__blk314#game.after_start_match"),
            s("WRESTLE::__blk314#game.after_pin_speed_in_case"),
            s("WRESTLE::__blk314#human_won.after_buyin_select"),
            s("WRESTLE::__blk314#finished_rumble.after_show_most_damage"),
            s("WRESTLE::__blk314#finished_rumble.after_do_fireworks"),
            s("WRESTLE::__blk314#finished_rumble.after_game_beaten"),
            s("WRESTLE::__blk314#rr_cpuwon.after_buyin_select"),
            s("WRESTLE::finished_game.after_do_fireworks"),
            s("WRESTLE::finished_game.after_show_wrestler_end_story"),
            s("WRESTLE::__blk314#no_stories.after_game_beaten"),
            s("WRESTLE::__blk314#no_stories.after_create_text_line"),
            s("SELECT::pregame_show.after_ask_belt_question"),
            s("SELECT::__blk361#oneplyrgm.after_ask_belt_question"),
            s("SELECT::__blk361#type_set.after_close_progress_screen"),
            s("SELECT::__blk361#belt_is_set.after_close_screen_line")};
    if (!error.empty()) return false;
    if (!register_native_entry(flow.entry, start_game_flow, "WRESTLE: game process") ||
        !register_native(flow.pregame, 1, pregame_show, "SELECT: pregame")) {
        error = "cannot register game process";
        return false;
    }
    return true;
}
} // namespace wwf::game
