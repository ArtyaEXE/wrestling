// LIFEBAR.ASM: the end of a round - announce_rnd_winner waits out any finishing move and buckoff, decides the
// winner (set_winner), counts the round, shows PERFECT, the plates and the icon; after the match's last round the
// award bars and the winner's music, else the dufus hints, the screen closing and opening on vertical lines
// (SCREEN.ASM OPEN/CLOSE_VERT_SCREEN_LINE) and the next round's start.
#include "game/integer_math.h"
#include "game/background.h"
#include "game/ladder_match.h"
#include "game/round_reset.h"
#include "game/palette.h"
#include "game/sound_port.h"
#include "game/lifebar.h"
#include "game/match_clock.h"
#include "game/match_flow.h"
#include "game/match_setup.h"
#include "game/held_controls.h"
#include "game/objects.h"
#include "game/award_icons.h"
#include "game/announcer_queue.h"
#include "game/mproc.h"
#include "game/process_pool.h"
#include "game/screen_bars.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <string>
#include <utility>
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
int start_dufus_messages(gsp_t *c, const ProcessTask &task);
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace M = eq::mproc;
namespace P = eq::plyr;
namespace Snd = eq::sound;

struct {
    uint32_t prcslp, sucide, pcnt, process_ptrs, finishing, winner_done, round_end, zflip, rumble, p1rounds, p2rounds,
        match_time, music, ok_to_die, streaks[2], match_count, match_over, halt, boxes_on, pstatus,
        current_round, which_screen, round_start, damage_mult, tunes;
    uint32_t game_over, perfect, round_top, round_bot, round_icon, end_awards, right_music,
        right_music2, tip, bell, change_skirts, do_rounds, timer_palette;
    uint32_t arw_bwait, fini_wake, perfect_wake, np_wake[2], wl0_wake, won_wake[3], awards_wake, wl1_wake, tip_wake,
        wl2_wake, dbox_wake, clock_wake[5];
    uint32_t after_dufus, after_close, after_open;
    // SCREEN.ASM vertical lines
    uint32_t what_speed, which_pal, top_left, bot_right, lines_vert, dumrets, line_palette,
        move_line, close_wake[2], open_wake[2], close_next, open_next;
} a;

native::Probe p_fini("announce_rnd_winner: a finishing move"), p_announced("announce_rnd_winner: one already"),
    p_bucking("announce_rnd_winner: a buckoff try"), p_alive("arw_bwait: both teams alive"),
    p_again("arw_bwait: another buckoff"), p_too_slow("arw_bwait: too slow"), p_end("announce_rnd_winner: round ends"),
    p_no_hits("announce_rnd_winner: no hits, game over"), p_two_round("announce_rnd_winner: two round award"),
    p_perfect("announce_rnd_winner: perfect"), p_match("announce_rnd_winner: match won"),
    p_last("announce_rnd_winner: the match's last round"), p_tip("announce_rnd_winner: a tip"),
    p_direct_awards("round awards: granted directly"),
    p_next("announce_rnd_winner: next round"), p_dbox("announce_rnd_winner: dufus box held"),
    p_cpu_won("announce_rnd_winner: the computer won"), p_timer("announce_rnd_winner: timer redrawn"),
    p_close_fast("CLOSE_VERT_SCREEN_LINE: a button, twice as fast");

uint32_t word(gsp_t *c, uint32_t at) { return rd_word(c, at); }

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return value == 0;
}

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }  // SLEEPK
int sleep_for(gsp_t *c, uint32_t ticks, uint32_t wake)                                              // SLEEP
{
    set_result_flags(c, ticks);
    return sleep(c, a.prcslp, ticks, wake);
}

// CALLA EXISTP (a0 the id, a1 the mask): a0 the process, Z: none.
uint32_t find_round_process(gsp_t *c, uint32_t id)
{
    c->r[A1] = 0;
    c->z = 1;
    set_result_flags(c, c->r[A1] = ~c->r[A1]);
    const Frame frame(c);
    return find_other_process(c, id, c->r[A1]);
}

bool kill_announcer(gsp_t *c)  // KILALL ANNC_PID
{
    c->r[A1] = 0;
    set_result_flags(c, c->r[A1] = ~c->r[A1]);
    return call_cpp<remove_masked_processes>(c, {{A0, G::ANNC_PID}});
}

bool sound(gsp_t *c, uint32_t snd) { return call_sound_word(c, snd); }


bool two(gsp_t *c, uint32_t rounds_word)  // MOVE @pNrounds,REG / CMPI 2,REG: Z
{
    return !gsp_sub(c, word(c, rounds_word), 2, 0);
}

// ---- SCREEN.ASM: the screen closing / opening on 8 vertical lines (a8 the speed, a9 the delay) ----

int next_line(gsp_t *c, bool opening, const ProcessTask &task)
{
    if (!play_task_sound(c, 18)) return 1;
    if (!spawn_process(c, task.slot, 0, a.move_line, task.locals) &&
        !create_child_with_diagnostics(c, task.slot, 0, a.move_line, task.locals, 0)) return 1;
    return sleep_task(c, a.prcslp, task.locals.a9, opening ? a.open_wake[0] : a.close_wake[0], task.locals);
}

RoundCurtain curtain_phase(bool opening) { return opening ? RoundCurtain::opening : RoundCurtain::closing; }
uint32_t curtain_return(bool opening) { return opening ? a.after_open : a.after_close; }

ProcessSlot *pending_curtain(gsp_t *c, uint32_t owner, bool opening)
{
    auto *slot = presentation_task(c, owner);
    if (!slot) return nullptr;
    const auto phase = curtain_phase(opening);
    if (const auto *saved = slot->presentation_if<RoundCurtain>()) return *saved == phase ? slot : nullptr;
    if (slot->presentation) return nullptr;
    const auto words = read_presentation_words(c, owner, 1);
    if (!words || (*words)[0] != curtain_return(opening)) return nullptr;
    restore_presentation(*slot, phase);
    return slot;
}

int line_slept(gsp_t *c, bool opening)
{
    auto task = read_process_task(c);
    if (!translated_modules() && !pending_curtain(c, task.slot, opening)) return invalid_presentation(c);
    auto &locals = task.locals;
    if (static_cast<int32_t>(--locals.a10) >= 0) return next_line(c, opening, task);
    return sleep_task(c, a.prcslp, locals.a8 - locals.a9 + 2, opening ? a.open_wake[1] : a.close_wake[1], locals);
}

bool resume_round_end_impl(gsp_t *c, uint32_t parent);
int screen_closed(gsp_t *c);
int screen_opened(gsp_t *c);

int lines_done(gsp_t *c, bool opening)
{
    auto &r = c->r;
    r[A1] = a.dumrets;
    wr_long(c, a.which_screen, r[A1]);
    r[A1] = 0;
    c->z = 1;
    wr_long(c, a.top_left, 0);
    wr_long(c, a.bot_right, 0);
    r[A7] = opening ? a.open_next : a.close_next;
    if (!translated_modules()) {
        auto *slot = pending_curtain(c, Process(c).base, opening);
        if (!slot) return invalid_presentation(c);
        finish_presentation(c, *slot, 1);
        return opening ? screen_opened(c) : screen_closed(c);
    }
    const auto parent = rd_long(c, r[A12]);  // RETP
    r[A12] += 32;
    if (resume_round_end_impl(c, parent)) return 1;
    set_program_counter(c, parent);
    return 1;
}

int lines_start(gsp_t *c, bool opening)
{
    ProcessTask task{Process(c).base, current_process_locals(c)};
    auto &locals = task.locals;
    if (opening) locals.a8 = static_cast<int16_t>(read_raw(c, a.what_speed, 16));
    else {
        if (poll_held_controls(c)) {
            native::hit(p_close_fast);
            locals.a8 >>= 1;
        }
        wr_word(c, a.what_speed, locals.a8);
    }
    const auto color = load_palette_color(c, a.line_palette);
    wr_word(c, a.which_pal, color);
    wr_long(c, a.top_left, opening ? 400u : 0u);  // [0,400]
    wr_long(c, a.bot_right, 0);
    constexpr auto full_height = 256u << 16;
    prepare_screen_bars(c, 0, opening ? 0 : full_height, opening ? full_height : 0);
    wr_long(c, a.which_screen, a.lines_vert);
    locals.a11 = signed_quotient(255u << 16, locals.a8).value;
    if (opening) locals.a11 = 0u - locals.a11;
    locals.a10 = 7;
    return next_line(c, opening, task);
}

int lines_start_saved(gsp_t *c, bool opening)
{
    if (!translated_modules() && !pending_curtain(c, Process(c).base, opening)) return invalid_presentation(c);
    return lines_start(c, opening);
}

// JSRP OPEN/CLOSE_VERT_SCREEN_LINE with a8 = 8, a9 = 1.
int jsrp_lines(gsp_t *c, bool opening)
{
    c->r[A8] = 8;
    c->r[A9] = 1;
    if (translated_modules()) push_process_return(c, curtain_return(opening));
    else if (!reserve_presentation(c, Process(c).base, curtain_phase(opening), 1)) return 1;
    return lines_start(c, opening);
}

// ---- announce_rnd_winner ----

int any_buckoff(gsp_t *c);
int round_ends(gsp_t *c);

int announce(gsp_t *c)
{
    auto &r = c->r;
    if (!zero(c, r[A14] = word(c, a.finishing))) {
        native::hit(p_fini);
        return sleep_ticks(c, 10, a.fini_wake);
    }
    if (find_round_process(c, G::ANNC_PID) != 0 || !zero(c, r[A14] = word(c, a.winner_done))) {
        native::hit(p_announced);
        return die(c, a.sucide);
    }
    return any_buckoff(c);
}

int any_buckoff(gsp_t *c)
{
    if (zero(c, wrestler_bucking(c))) return round_ends(c);
    native::hit(p_bucking);
    return sleep_for(c, 90, a.arw_bwait);
}

// arw_bwait (woken early by a wrestler's ANI_LOOP with his DID_PIN set): new buckoffs seen; with both teams alive
// the process ends, with another buckoff it waits again, else nobody may buck off any more and the round ends.
int arw_bwait(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = a.process_ptrs;
    r[A3] = 0;
    for (r[A1] = G::NUM_WRES; r[A1]; --r[A1]) {
        r[A2] = wrestler_at_slot(c, r[A0]);
        r[A0] += 32;
        if (zero(c, r[A2])) continue;
        r[A14] = rd_long(c, r[A2] + P::STATUS_FLAGS);
        if (!((r[A14] >> P::B_NEW_BUCKOFF) & 1)) continue;
        r[A14] &= ~P::M_NEW_BUCKOFF;
        wr_long(c, r[A2] + P::STATUS_FLAGS, r[A14]);
        r[A3] = gsp_add(c, r[A3], 1, 0);
    }
    if (!gsp_sub(c, live_teams(c), 3, 0)) {
        native::hit(p_alive);
        return die(c, a.sucide);
    }
    if (!zero(c, r[A3])) {
        native::hit(p_again);
        return any_buckoff(c);
    }
    native::hit(p_too_slow);
    r[A0] = a.process_ptrs;
    r[A3] = 0;
    for (r[A1] = G::NUM_WRES; r[A1]; --r[A1]) {
        r[A2] = wrestler_at_slot(c, r[A0]);
        r[A0] += 32;
        if (zero(c, r[A2])) continue;
        wr_word(c, r[A2] + P::BUCKOFF_COUNT, r[A3]);
        r[A14] = (rd_long(c, r[A2] + P::STATUS_FLAGS) & ~P::M_DO_BUCKOFF) | P::M_NO_BUCKOFF;
        c->z = r[A14] == 0;
        wr_long(c, r[A2] + P::STATUS_FLAGS, r[A14]);
    }
    return round_ends(c);
}

int round_ends(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_end);
    set_result_flags(c, r[A0] = rd_long(c, a.pcnt));
    wr_long(c, a.round_end, r[A0]);
    wr_word(c, a.winner_done, r[A14] = 1);
    prevent_buckoffs(c);
    wr_long(c, a.zflip, r[A0] = G::ZFLIP_FOR_SURE);
    if (!sound(c, Snd::CROWD_VICTORY_LOOP)) return 1;
    const auto winner = decide_round(c);
    if (!winner) {
        native::hit(p_no_hits);
        if (!create(c, 0, a.game_over)) return 1;
        return die(c, a.sucide);
    }
    r[A3] = gsp_add(c, gsp_sll(c, *winner, 5), a.process_ptrs, 0);
    r[A10] = wrestler_at_slot(c, r[A3]);
    if (two(c, a.p1rounds) || two(c, a.p2rounds)) {
        r[A0] = word(c, a.p1rounds);
        r[A3] = word(c, a.p2rounds) | r[A0];
        if (!gsp_sub(c, r[A3], 2, 0)) {
            bool world_final;
            { const Frame frame(c); world_final = eight_on_one(c); }
            if (!world_final) {
                native::hit(p_two_round);
                if (!credit_wrestler(c, r[A10], G::TWO_RND_AWD, AwardScope::match)) return 1;
            }
        }
        if (!call_cpp<store_total_match_time>(c)) return 1;
    } else if (!call_cpp<store_round_time>(c)) return 1;
    if (check_perfect_match(c, r[A10])) {
        native::hit(p_perfect);
        if (!credit_wrestler(c, r[A10], G::PERFECT_AWD, AwardScope::match)) return 1;
        if (!create(c, G::ADD_INIT_PID, a.perfect)) return 1;
        return sleep_for(c, 55 + 50, a.perfect_wake);
    }
    return sleep_ticks(c, 30, a.np_wake[0]);
}

int not_perfect(gsp_t *c) { return sleep_ticks(c, 30, a.np_wake[0]); }

int match_over_call(gsp_t *c)
{
    if (!sound(c, 27)) return 1;
    if (!call_cpp<announce_match_result>(c, {{A0, word(c, c->r[A10] + P::PLYR_SIDE)}})) return 1;
    return sleep_ticks(c, 20, a.np_wake[1]);
}

int won_fall(gsp_t *c);

// #go0: a9 the round's plate (0 first fall, 1 second, 2 the match).
int plates(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = word(c, a.p1rounds);
    if (!gsp_sub(c, r[A9], 2, 0)) r[A9] = 2;
    else if (r[A14] = word(c, a.p2rounds), !gsp_sub(c, r[A14], 2, 0)) r[A9] = 2;
    else r[A9] = gsp_sub(c, gsp_add(c, r[A9], r[A14], 0), 1, 0);
    return won_fall(c);
}

int wait_press(gsp_t *c)  // #wl0
{
    auto &r = c->r;
    const auto held = poll_held_controls(c);
    if (held != 0 || !--r[A9]) return plates(c);
    return sleep_ticks(c, 1, a.wl0_wake);
}

int after_match_over(gsp_t *c)
{
    auto &r = c->r;
    if (!two(c, a.p1rounds) && !two(c, a.p2rounds)) return plates(c);
    native::hit(p_match);
    r[A0] = 0;
    c->z = 1;
    wr_word(c, a.music, 0);
    if (!call_cpp<increment_streaks>(c)) return 1;
    if (zero(c, r[A14] = word(c, a.rumble)) && !call_cpp<replace_wins>(c)) return 1;
    set_result_flags(c, r[A9] = D::TSEC);
    return sleep_ticks(c, 1, a.wl0_wake);
}

int won_fall(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = word(c, r[A10] + P::PLYR_SIDE);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xC4}})) return 1;
    if (!create(c, G::ANNC_PID, a.round_top)) return 1;
    return sleep_ticks(c, 15, a.won_wake[0]);
}

int not_end(gsp_t *c);
int last_round_wait(gsp_t *c);

int round_awards(gsp_t *c)
{
    auto &r = c->r;
    if (owns_process_frame(c) && c->fs[1] == 32) {
        native::hit(p_direct_awards);
        grant_round_victory_awards(c, r[A10]);
    } else if (!call_cpp<quick_victory>(c) || !call_cpp<defeated_human>(c) || !call_cpp<comeback_victory>(c)) {
        return 1;
    }
    if (!call_cpp<accumulate_round>(c)) return 1;
    { const Frame frame(c); clear_speech_history(c); }
    if (!two(c, a.p1rounds) && !two(c, a.p2rounds)) return not_end(c);
    native::hit(p_last);
    if (!call_cpp<redeem_streak>(c)) return 1;
    r[A0] = 0;
    c->z = 1;
    wr_long(c, a.ok_to_die, 0);
    const auto saved = current_process_locals(c);
    const auto owner = Process(c).base;
    if (!spawn_process(c, owner, G::AWARD_PID, a.end_awards, saved) &&
        !create_child_with_diagnostics(c, owner, G::AWARD_PID, a.end_awards, saved, 0)) return 1;
    if (!create(c, G::SOUND_PID, a.right_music)) return 1;
    if (!zero(c, r[A0] = word(c, a.rumble))) return last_round_wait(c);
    return sleep_ticks(c, 1, a.awards_wake);
}

int awards_wait(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_long(c, a.ok_to_die);
    gsp_sub(c, r[A0], 3, 0);
    if (static_cast<int32_t>(r[A0]) < 3) return sleep_ticks(c, 1, a.awards_wake);
    return last_round_wait(c);
}

int last_round_wait(gsp_t *c)
{
    set_result_flags(c, c->r[A9] = D::TSEC * 3);
    return sleep_ticks(c, 1, a.wl1_wake);
}

int match_end(gsp_t *c);

int last_round_tick(gsp_t *c)
{
    auto &r = c->r;
    const auto held = poll_held_controls(c);
    if (held == 0 && --r[A9]) return sleep_ticks(c, 1, a.wl1_wake);
    r[A0] = 4;
    wr_long(c, a.ok_to_die, 4);
    if (!kill_announcer(c)) return 1;
    r[A0] = 25;
    bool tip = false;
    r[A1] = word(c, a.streaks[0]);
    if (zero(c, r[A1])) r[A1] = word(c, a.streaks[1]);
    if (!zero(c, r[A1])) {
        r[A1] %= r[A0];
        c->v = 0;
        c->z = r[A1] == 0;
        tip = r[A1] == 0;
    }
    if (!tip) {
        r[A0] = 100;
        r[A1] = word(c, a.match_count);
        r[A1] %= r[A0];
        c->v = 0;
        c->z = r[A1] == 0;
        tip = r[A1] == 0;
    }
    if (tip) {
        native::hit(p_tip);
        if (!create(c, 0x4000, a.tip)) return 1;
        return sleep_ticks(c, 2, a.tip_wake);
    }
    return match_end(c);
}

int match_end(gsp_t *c)
{
    auto &r = c->r;
    if (zero(c, r[A0] = word(c, a.music)) && !create(c, G::SOUND_PID, a.right_music2)) return 1;
    r[A0] = 2;
    wr_word(c, a.match_over, 2);
    if (!call_cpp<stop_sound_channels>(c)) return 1;
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x4D}})) return 1;
    r[A0] = 0;
    c->z = 1;
    wr_word(c, a.halt, 0);
    return die(c, a.sucide);
}

int between_rounds_wait(gsp_t *c);

int not_end(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_next);
    if (zero(c, r[A14] = word(c, a.rumble))) {
        return start_dufus_messages(c, {Process(c).base, current_process_locals(c)});
    }
    return between_rounds_wait(c);
}

int between_rounds_wait(gsp_t *c)
{
    set_result_flags(c, c->r[A9] = 105);
    return sleep_ticks(c, 1, a.wl2_wake);
}

int death_ok(gsp_t *c);

int between_rounds_tick(gsp_t *c)
{
    auto &r = c->r;
    const auto held = poll_held_controls(c);
    if (held == 0 && --r[A9]) return sleep_ticks(c, 1, a.wl2_wake);
    if (!zero(c, r[A0] = rd_long(c, a.boxes_on))) {
        gsp_sub(c, r[A9], 50, 0);
        if (static_cast<int32_t>(r[A9]) > 50) {
            native::hit(p_dbox);
            r[A9] = gsp_sub(c, r[A9], 50, 0);
            return sleep_ticks(c, 1, a.dbox_wake);
        }
    }
    return death_ok(c);
}

int dbox_tick(gsp_t *c)
{
    if (--c->r[A9]) return sleep_ticks(c, 1, a.dbox_wake);
    return death_ok(c);
}

int death_ok(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 1;
    wr_long(c, a.ok_to_die, 1);
    if (!kill_announcer(c)) return 1;
    r[A5] = word(c, a.pstatus);
    bool humans = !gsp_sub(c, r[A5], 3, 0);
    if (!humans) {
        r[A3] = word(c, r[A10] + P::PLYRNUM);
        gsp_sub(c, r[A3], 2, 0);
        humans = static_cast<int32_t>(r[A3]) >= 2;
    }
    if (humans) {
        r[A1] = rd_long(c, r[A10] + P::WHOIHIT);
        r[A5] = word(c, r[A1] + P::PLYRNUM);
    } else {
        native::hit(p_cpu_won);
        r[A5] = gsp_sub(c, gsp_srl(c, gsp_sll(c, ~r[A5], 30), 30), 1, 0);
    }
    { const Frame frame(c); clear_speech_history(c); }
    r[A1] = word(c, a.current_round);
    const auto music = gsp_sub(c, r[A1], 2, 0) ? 17u : 16u;
    if (!call_sound_word(c, music)) return 1;
    return jsrp_lines(c, false);
}

int screen_closed(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = a.lines_vert;
    wr_long(c, a.which_screen, r[A1]);
    delete_objects_by_id(c, G::CLSNEUT | G::TYPTEXT | G::SUBMES1);
    wr_long(c, a.zflip, r[A0] = G::ZFLIP_POS);
    if (!reset_next_round(c)) return 1;
    r[A0] = G::TIMER_PID;
    r[A1] = 0xFFFFFFFFu;
    bool timer_found;
    { const Frame frame(c); timer_found = find_other_process(c, r[A0], r[A1]) != 0; }
    if (timer_found) {
        native::hit(p_timer);
        if (!refresh_match_clock(c, r[A0], a.timer_palette)) return 1;
    }
    r[A0] = 0;
    c->z = 1;
    wr_word(c, a.damage_mult, 0);
    if (!call_cpp<update_health_sprite>(c, {{A0, 0}}) || !call_cpp<update_health_sprite>(c, {{A0, 1}})) return 1;
    if (!call_cpp<position_match_camera>(c) || !call_cpp<init_skirts>(c) || !call_cpp<update_main_background>(c)) return 1;
    if (!create(c, G::SOUND_PID, a.bell)) return 1;
    r[A0] = 1;
    wr_word(c, a.halt, 1);
    return sleep_ticks(c, 1, a.clock_wake[0]);
}

int clock_1(gsp_t *c)
{
    if (!call_cpp<update_main_background>(c) || !create(c, G::SKIRT_PID, a.change_skirts)) return 1;
    return sleep_ticks(c, 1, a.clock_wake[1]);
}
int clock_2(gsp_t *c)
{
    if (!call_cpp<update_main_background>(c)) return 1;
    return sleep_ticks(c, 1, a.clock_wake[2]);
}
int clock_3(gsp_t *c) { return jsrp_lines(c, true); }
int screen_opened(gsp_t *c)
{
    if (!create(c, G::ANNC_PID, a.do_rounds)) return 1;
    return sleep_for(c, 50, a.clock_wake[3]);
}
int clock_4(gsp_t *c)
{
    if (!call_cpp<announce_next_round>(c)) return 1;
    c->r[A0] = 0;
    wr_word(c, a.halt, 0);
    return sleep_for(c, 40, a.clock_wake[4]);
}
int clock_5(gsp_t *c)
{
    auto &r = c->r;
    for (const uint32_t cls : {G::CLSNEUT | G::TYPTEXT | G::SUBMES1, G::CLSNEUT | G::TYPTEXT | G::SUBTXT})
        delete_objects_by_id(c, cls);
    r[A0] = 0;
    c->z = 1;
    wr_word(c, a.halt, 0);
    set_result_flags(c, r[A14] = rd_long(c, a.pcnt));
    wr_long(c, a.round_start, r[A14]);
    return die(c, a.sucide);
}

// DO_RIGHT_MUSIC (process; a10 the winner): after 55 ticks, DO_RIGHT_MUSIC2: his tune.
int right_music2(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 1;
    wr_word(c, a.music, 1);
    r[A11] = gsp_add(c, gsp_sll(c, word(c, r[A10] + P::WRESTLERNUM), 4), a.tunes, 0);
    if (!call_sound_word(c, word(c, r[A11]))) return 1;
    return die(c, a.sucide);
}

bool resume_round_end_impl(gsp_t *c, uint32_t parent)
{
    if (!a.after_dufus) return false;
    if (parent == a.after_dufus) between_rounds_wait(c);
    else if (parent == a.after_close) screen_closed(c);
    else if (parent == a.after_open) screen_opened(c);
    else return false;
    return true;
}
}  // namespace

// The end of show_dufus_messages (RETP) back in announce_rnd_winner.
bool resume_round_end(gsp_t *c, uint32_t parent) { return resume_round_end_impl(c, parent); }
uint32_t legacy_round_hint_return() { return a.after_dufus; }
int resume_after_round_hint(gsp_t *c) { return between_rounds_wait(c); }

bool register_lifebar_round_end(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_background_scene(s);
    bind_palette_allocation(s);
    bind_sound_port(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.pcnt = s("PCNT");
    a.process_ptrs = s("process_ptrs");
    a.finishing = s("in_finish_move");
    a.winner_done = s("annc_rnd_winner_done");
    a.round_end = s("round_end_time");
    a.zflip = s("ZFLIP_POS_VAR");
    a.rumble = s("royal_rumble");
    a.p1rounds = s("p1rounds");
    a.p2rounds = s("p2rounds");
    a.match_time = s("match_time");
    a.music = s("MUSIC_HAP");
    a.ok_to_die = s("award_ok_to_die");
    a.streaks[0] = s("p1winstreak");
    a.streaks[1] = s("p2winstreak");
    a.match_count = s("match_cnt");
    a.match_over = s("match_over");
    a.halt = s("HALT");
    a.boxes_on = s("dboxes_on");
    a.pstatus = s("PSTATUS");
    a.current_round = s("current_round");
    a.which_screen = s("WHICH_SCREEN");
    a.round_start = s("round_start_time");
    a.damage_mult = s("DAM_MULT");
    a.tunes = s("__blk375#wrestler_tunes");
    bind_award_icons(s);
    bind_award_totals(s);
    bind_round_commentary(s);
    bind_next_round_voice(s);
    bind_round_times(s);
    bind_match_results(s);
    bind_screen_lines(s);
    bind_held_controls(s);
    bind_object_lists(s);
    bind_ladder_match(s);
    bind_round_reset(s);
    bind_life_data(s);
    bind_match_timer(s);
    bind_round_result(s);
    bind_skirts(s);
    bind_win_streaks(s);
    a.game_over = s("do_game_over");
    a.perfect = s("CREATE_PERFECT");
    a.round_top = s("CREATE_END_ROUND_TOP");
    a.round_bot = s("CREATE_END_ROUND_BOT");
    a.round_icon = s("CREATE_END_ROUND_ICON");
    a.end_awards = s("create_end_rnd_awards");
    a.right_music = s("DO_RIGHT_MUSIC");
    a.right_music2 = s("DO_RIGHT_MUSIC2");
    a.tip = s("show_mk3_tip");
    a.bell = s("ring_bell");
    a.change_skirts = s("CHANGE_SKIRTS2");
    a.do_rounds = s("DO_ROUNDS");
    a.timer_palette = s("WGFS_W_P");
    a.arw_bwait = s("arw_bwait");
    a.fini_wake = s("LIFEBAR::__blk375.fini_wait.wake");
    a.perfect_wake = s("LIFEBAR::timer_updated.wake");
    a.np_wake[0] = s("LIFEBAR::__blk375.not_perfect.wake1");
    a.np_wake[1] = s("LIFEBAR::__blk375.not_perfect.wake2");
    a.wl0_wake = s("LIFEBAR::__blk375.wl0.wake");
    a.won_wake[0] = s("LIFEBAR::__blk375.won_fall.wake1");
    a.won_wake[1] = s("LIFEBAR::__blk375.won_fall.wake2");
    a.won_wake[2] = s("LIFEBAR::__blk375.won_fall.wake3");
    a.awards_wake = s("LIFEBAR::__blk375.wait_awards_dead.wake");
    a.wl1_wake = s("LIFEBAR::__blk375.wl1.wake");
    a.tip_wake = s("LIFEBAR::__blk375.do_tip.wake");
    a.wl2_wake = s("LIFEBAR::__blk375.wl2.wake");
    a.dbox_wake = s("LIFEBAR::__blk375.dbox_wait.wake");
    for (unsigned i = 0; i < 5; ++i)
        a.clock_wake[i] = s(("LIFEBAR::dont_update_clock.wake" + std::to_string(i + 1)).c_str());
    a.after_dufus = s("LIFEBAR::__blk375#not_end.after_show_dufus_messages");
    a.after_close = s("LIFEBAR::NO_LOWER.after_close_vert_screen_line");
    a.after_open = s("LIFEBAR::dont_update_clock.after_open_vert_screen_line");
    a.what_speed = s("WHAT_SPEED");
    a.which_pal = s("which_pal");
    a.top_left = s("TOP_LEFT");
    a.bot_right = s("BOT_RIGHT");
    a.lines_vert = s("LINES_VERT");
    a.dumrets = s("DUMRETS");
    a.line_palette = s("HORZTRN1P");
    a.move_line = s("MOVE_LINE_VERT");
    a.close_wake[0] = s("SCREEN::.NEXT_LINE2A.wake1");
    a.close_wake[1] = s("SCREEN::.NEXT_LINE2A.wake2");
    a.open_wake[0] = s("SCREEN::.NEXT_LINE2B.wake1");
    a.open_wake[1] = s("SCREEN::.NEXT_LINE2B.wake2");
    a.close_next = s("MOVE_LINE_VERT");
    a.open_next = s("CLOSE_VERT_SCREEN_LINE");
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("announce_rnd_winner"), announce},
        {a.fini_wake, announce},
        {a.arw_bwait, arw_bwait},
        {a.perfect_wake, not_perfect},
        {a.np_wake[0], match_over_call},
        {a.np_wake[1], after_match_over},
        {a.wl0_wake, wait_press},
        {a.won_wake[0],
         [](gsp_t *c) { return create(c, G::ANNC_PID, a.round_bot) ? sleep_ticks(c, 10, a.won_wake[1]) : 1; }},
        {a.won_wake[1],
         [](gsp_t *c) { return create(c, G::ANNC_PID, a.round_icon) ? sleep_ticks(c, 20, a.won_wake[2]) : 1; }},
        {a.won_wake[2], round_awards},
        {a.awards_wake, awards_wait},
        {a.wl1_wake, last_round_tick},
        {a.tip_wake, match_end},
        {a.wl2_wake, between_rounds_tick},
        {a.dbox_wake, dbox_tick},
        {a.clock_wake[0], clock_1},
        {a.clock_wake[1], clock_2},
        {a.clock_wake[2], clock_3},
        {a.clock_wake[3], clock_4},
        {a.clock_wake[4], clock_5},
        {a.right_music, [](gsp_t *c) { return sleep_for(c, 55, a.right_music2); }},
        {a.right_music2, right_music2},
        {s("OPEN_VERT_SCREEN_LINE"), [](gsp_t *c) { return lines_start_saved(c, true); }},
        {s("CLOSE_VERT_SCREEN_LINE"), [](gsp_t *c) { return lines_start_saved(c, false); }},
        {a.open_wake[0], [](gsp_t *c) { return line_slept(c, true); }},
        {a.close_wake[0], [](gsp_t *c) { return line_slept(c, false); }},
        {a.open_wake[1], [](gsp_t *c) { return lines_done(c, true); }},
        {a.close_wake[1], [](gsp_t *c) { return lines_done(c, false); }},
    };
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "end of round")) {
            error = "cannot register the end of the round";
            return false;
        }
    return register_round_result(s);
}
}  // namespace wwf::game
