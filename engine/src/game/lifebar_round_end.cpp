// LIFEBAR.ASM: the end of a round - announce_rnd_winner waits out any finishing move and buckoff, decides the
// winner (set_winner), counts the round, shows PERFECT, the plates and the icon; after the match's last round the
// award bars and the winner's music, else the dufus hints, the screen closing and opening on vertical lines
// (SCREEN.ASM OPEN/CLOSE_VERT_SCREEN_LINE) and the next round's start.
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <string>
#include <utility>

namespace wwf::game {
int start_dufus_messages(gsp_t *c);  // award_dufus.cpp: JSRP show_dufus_messages
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace M = eq::mproc;
namespace P = eq::plyr;
namespace Snd = eq::sound;

struct {
    uint32_t prcslp, sucide, pcnt, process_ptrs, finishing, winner_done, round_end, zflip, rumble, p1rounds, p2rounds,
        match_time, match_winner, music, ok_to_die, streaks[2], match_count, match_over, halt, boxes_on, pstatus,
        current_round, which_screen, round_start, damage_mult, tunes;
    uint32_t exists, bucking, live_bits, set_all_buckoffs, sndsnd, calc_time[2], is_8_on_1, match_award, is_perfect,
        match_over_call, increment_wins, replace_wins, buttons2, quick_win, beat_human, comeback, accumulate,
        clear_speech, winstreak, kill_channels, del_class, reset_round[2], update_timer, pal_getf, scroller, skirts,
        background, vince, game_over, perfect, round_top, round_bot, round_icon, end_awards, right_music,
        right_music2, tip, bell, change_skirts, do_rounds, timer_palette;
    uint32_t arw_bwait, fini_wake, perfect_wake, np_wake[2], wl0_wake, won_wake[3], awards_wake, wl1_wake, tip_wake,
        wl2_wake, dbox_wake, clock_wake[5];
    uint32_t after_dufus, after_close, after_open;
    // SCREEN.ASM vertical lines
    uint32_t what_speed, which_pal, top_left, bot_right, lines_vert, dumrets, line_palette, set_initial_lines,
        move_line, close_wake[2], open_wake[2], close_next, open_next;
} a;

native::Probe p_fini("announce_rnd_winner: a finishing move"), p_announced("announce_rnd_winner: one already"),
    p_bucking("announce_rnd_winner: a buckoff try"), p_alive("arw_bwait: both teams alive"),
    p_again("arw_bwait: another buckoff"), p_too_slow("arw_bwait: too slow"), p_end("announce_rnd_winner: round ends"),
    p_no_hits("announce_rnd_winner: no hits, game over"), p_two_round("announce_rnd_winner: two round award"),
    p_perfect("announce_rnd_winner: perfect"), p_match("announce_rnd_winner: match won"),
    p_last("announce_rnd_winner: the match's last round"), p_tip("announce_rnd_winner: a tip"),
    p_next("announce_rnd_winner: next round"), p_dbox("announce_rnd_winner: dufus box held"),
    p_cpu_won("announce_rnd_winner: the computer won"), p_timer("announce_rnd_winner: timer redrawn"),
    p_live_pin("set_winner: a pinner"), p_live("set_winner: a live one"), p_bogus("set_winner: none alive"),
    p_final("set_winner: final match, counts double"), p_mw("set_winner: match won"),
    p_timeout("set_winner: time out"), p_drones("set_winner: time out, the computer's team"),
    p_tie("set_winner: tie, last hit"), p_t2("set_winner: team 2 has more life"),
    p_t1("set_winner: team 1 has more life"), p_close_fast("CLOSE_VERT_SCREEN_LINE: a button, twice as fast");

uint32_t word(gsp_t *c, uint32_t at) { return rd_word(c, at); }

bool zero(gsp_t *c, uint32_t value)
{
    set_result_flags(c, value);
    return c->z;
}

int sleep_ticks(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }  // SLEEPK
int sleep_for(gsp_t *c, uint32_t ticks, uint32_t wake)                                              // SLEEP
{
    set_result_flags(c, ticks);
    return sleep(c, a.prcslp, ticks, wake);
}

// CALLA EXISTP (a0 the id, a1 the mask): a0 the process, Z: none.
bool exists(gsp_t *c, uint32_t id)
{
    c->r[A1] = 0;
    c->z = 1;
    set_result_flags(c, c->r[A1] = ~c->r[A1]);
    return call(c, a.exists, {{A0, id}});
}

bool kill_announcer(gsp_t *c)  // KILALL ANNC_PID
{
    c->r[A1] = 0;
    set_result_flags(c, c->r[A1] = ~c->r[A1]);
    return call_cpp<remove_masked_processes>(c, {{A0, G::ANNC_PID}});
}

bool sound(gsp_t *c, uint32_t snd) { return call(c, a.sndsnd, {{A3, snd}}); }

// MATCH_AWARD reg,award: PUSH a0,a10 / CALLA match_award / PULL a0,a10.
bool match_award(gsp_t *c, uint32_t who, uint32_t award)
{
    auto &r = c->r;
    const auto a0 = r[A0], a10 = r[A10];
    r[SP] -= 64;
    const bool ok = call(c, a.match_award, {{A0, who}, {A10, award}});
    r[SP] += 64;
    r[A10] = a10;
    r[A0] = a0;
    return ok;
}

bool two(gsp_t *c, uint32_t rounds_word)  // MOVE @pNrounds,REG / CMPI 2,REG: Z
{
    return !gsp_sub(c, word(c, rounds_word), 2, 0);
}

// ---- set_winner ----

// #a2wins: the winner's side's round count (two in the final match and the rumble); match_winner at two; a3 his
// PLYRNUM.
bool award_round(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = a.p1rounds;
    r[A1] = 1;
    if (!zero(c, r[A4] = word(c, r[A2] + P::PLYR_SIDE))) {
        r[A0] = a.p2rounds;
        r[A1] = 2;
    }
    r[A4] = gsp_add(c, word(c, r[A0]), 2, 0);
    if (!call(c, a.is_8_on_1)) return false;
    if (c->c) native::hit(p_final);
    else if (zero(c, r[A14] = word(c, a.rumble))) r[A4] = gsp_sub(c, r[A4], 1, 0);
    wr_word(c, r[A0], r[A4]);
    if (!gsp_sub(c, r[A4], 2, 0)) {
        native::hit(p_mw);
        wr_word(c, a.match_winner, r[A1]);
    }
    set_result_flags(c, r[A3] = word(c, r[A2] + P::PLYRNUM));
    return true;
}

// The first active wrestler (#bogus); none: a2 = -1 (N).
bool any_winner(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_bogus);
    r[A1] = a.process_ptrs;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        r[A2] = rd_long(c, r[A1]);
        r[A1] += 32;
        if (!zero(c, r[A2])) return award_round(c);
    }
    set_result_flags(c, r[A2] = 0xFFFFFFFFu);
    return true;
}

// set_winner: a3 the PLYRNUM of a winner (the pinner if any); N (a2 = -1): nobody landed a hit, game over.
bool set_winner(gsp_t *c)
{
    auto &r = c->r;
    if (!zero(c, r[A14] = rd_long(c, a.match_time))) {
        r[A1] = a.process_ptrs;
        r[A3] = 0;
        for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
            r[A2] = rd_long(c, r[A1]);
            r[A1] += 32;
            if (zero(c, r[A2])) continue;
            r[A14] = word(c, r[A2] + P::PLYRMODE);
            if (!gsp_sub(c, r[A14], P::MODE_DEAD, 0)) continue;
            r[A14] = word(c, r[A2] + P::STATUS_FLAGS);
            if ((r[A14] >> P::B_DID_PIN) & 1) {
                native::hit(p_live_pin);
                return award_round(c);
            }
            r[A3] = r[A2];
        }
        if (!zero(c, r[A2] = r[A3])) {
            native::hit(p_live);
            return award_round(c);
        }
        return any_winner(c);
    }
    native::hit(p_timeout);
    r[A2] = rd_long(c, a.process_ptrs + 0x40);
    if (!call(c, a.is_8_on_1)) return false;
    if (c->c || !zero(c, r[A14] = word(c, a.rumble))) {
        native::hit(p_drones);
        return award_round(c);
    }
    r[A4] = r[A5] = r[A6] = r[A7] = 0;
    r[A8] = a.process_ptrs;
    for (r[A9] = G::NUM_WRES; r[A9]; --r[A9]) {
        r[A10] = rd_long(c, r[A8]);
        r[A8] += 32;
        if (zero(c, r[A10])) continue;
        r[A1] = word(c, r[A10] + P::PLYRNUM);
        {
            const Frame f(c);
            get_health(c);
        }
        if (zero(c, r[A14] = word(c, r[A10] + P::PLYR_SIDE))) {
            r[A4] = gsp_add(c, r[A4], 1, 0);
            r[A5] = gsp_add(c, r[A5], r[A0], 0);
        } else {
            r[A6] = gsp_add(c, r[A6], 1, 0);
            r[A7] = gsp_add(c, r[A7], r[A0], 0);
        }
    }
    gsp_divu(c, A4, A5);
    gsp_divu(c, A6, A7);
    gsp_sub(c, r[A7], r[A5], 0);
    uint32_t side;
    if (c->n ^ c->v) {
        native::hit(p_t1);
        side = 0;
    } else if (!c->z) {
        native::hit(p_t2);
        side = 1;
    } else {
        native::hit(p_tie);
        r[A8] = a.process_ptrs;
        r[A0] = r[A1] = 0;
        for (r[A9] = G::NUM_WRES; r[A9]; --r[A9]) {
            r[A10] = rd_long(c, r[A8]);
            r[A8] += 32;
            if (zero(c, r[A10])) continue;
            r[A14] = rd_long(c, r[A10] + P::LAST_HIT_TIME);
            gsp_sub(c, r[A14], r[A0], 0);
            if ((c->n ^ c->v) || c->z) continue;
            r[A0] = r[A14];
            r[A1] = word(c, r[A10] + P::PLYR_SIDE);
        }
        if (zero(c, r[A0])) {
            set_result_flags(c, r[A2] = 0xFFFFFFFFu);
            return true;
        }
        side = !zero(c, r[A1]);
    }
    r[A4] = side;
    r[A1] = a.process_ptrs;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        r[A2] = rd_long(c, r[A1]);
        r[A1] += 32;
        if (zero(c, r[A2])) continue;
        r[A14] = word(c, r[A2] + P::PLYRMODE);
        if (!gsp_sub(c, r[A14], P::MODE_DEAD, 0)) continue;
        r[A14] = word(c, r[A2] + P::PLYR_SIDE);
        if (gsp_sub(c, r[A4], r[A14], 0)) continue;
        r[A3] = word(c, r[A2] + P::PLYRNUM);
        return award_round(c);
    }
    return any_winner(c);
}

// ---- SCREEN.ASM: the screen closing / opening on 8 vertical lines (a8 the speed, a9 the delay) ----

struct Lines {
    bool opening;
};

int lines_sleep(gsp_t *c, uint32_t ticks, uint32_t wake) { return sleep(c, a.prcslp, ticks, wake); }

int next_line(gsp_t *c, bool opening)
{
    auto &r = c->r;
    if (!call_cpp<play_sound_effect>(c, {{A0, 18}})) return 1;
    if (!create(c, 0, a.move_line)) return 1;
    r[A0] = r[A9];
    return lines_sleep(c, r[A0], opening ? a.open_wake[0] : a.close_wake[0]);
}

int line_slept(gsp_t *c, bool opening)
{
    auto &r = c->r;
    r[A10] = gsp_sub(c, r[A10], 1, 0);
    if (!c->n) return next_line(c, opening);
    r[A0] = gsp_add(c, gsp_sub(c, r[A8], r[A9], 0), 2, 0);
    return lines_sleep(c, r[A0], opening ? a.open_wake[1] : a.close_wake[1]);
}

bool resume_round_end_impl(gsp_t *c, uint32_t parent);

int lines_done(gsp_t *c, bool opening)
{
    auto &r = c->r;
    r[A1] = a.dumrets;
    wr_long(c, a.which_screen, r[A1]);
    r[A1] = 0;
    c->z = 1;
    wr_long(c, a.top_left, 0);
    wr_long(c, a.bot_right, 0);
    const auto parent = rd_long(c, r[A12]);  // RETP
    r[A12] += 32;
    r[A7] = opening ? a.open_next : a.close_next;
    if (resume_round_end_impl(c, parent)) return 1;
    c->pc = parent;
    return 1;
}

int lines_start(gsp_t *c, bool opening)
{
    auto &r = c->r;
    if (opening) r[A8] = word(c, a.what_speed);
    else {
        if (!call(c, a.buttons2)) return 1;
        if (!c->z) {
            native::hit(p_close_fast);
            r[A8] = gsp_srl(c, r[A8], 1);
        }
        wr_word(c, a.what_speed, r[A8]);
    }
    if (!call(c, a.pal_getf, {{A0, a.line_palette}})) return 1;
    wr_word(c, a.which_pal, r[A0]);
    r[A1] = opening ? 400u : 0u;  // [0,400]
    wr_long(c, a.top_left, r[A1]);
    r[A1] = 0;
    wr_long(c, a.bot_right, 0);
    if (opening) {
        r[A0] = 256u << 16;
        r[A1] = 0;
    } else {
        r[A0] = 0;
        r[A1] = 256u << 16;
    }
    r[A3] = 0;
    if (!call(c, a.set_initial_lines)) return 1;
    r[A1] = a.lines_vert;
    wr_long(c, a.which_screen, r[A1]);
    r[A11] = 255u << 16;
    gsp_divs(c, A8, A11);
    if (opening) r[A11] = gsp_sub(c, 0, r[A11], 0);
    r[A10] = 7;
    return next_line(c, opening);
}

// JSRP OPEN/CLOSE_VERT_SCREEN_LINE with a8 = 8, a9 = 1.
int jsrp_lines(gsp_t *c, bool opening, uint32_t back)
{
    c->r[A8] = 8;
    c->r[A9] = 1;
    push_process_return(c, back);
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
    if (!exists(c, G::ANNC_PID)) return 1;
    if (!c->z || !zero(c, r[A14] = word(c, a.winner_done))) {
        native::hit(p_announced);
        return die(c, a.sucide);
    }
    return any_buckoff(c);
}

int any_buckoff(gsp_t *c)
{
    auto &r = c->r;
    if (!call(c, a.bucking)) return 1;
    if (zero(c, r[A0])) return round_ends(c);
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
        r[A2] = rd_long(c, r[A0]);
        r[A0] += 32;
        if (zero(c, r[A2])) continue;
        r[A14] = rd_long(c, r[A2] + P::STATUS_FLAGS);
        if (!((r[A14] >> P::B_NEW_BUCKOFF) & 1)) continue;
        r[A14] &= ~P::M_NEW_BUCKOFF;
        wr_long(c, r[A2] + P::STATUS_FLAGS, r[A14]);
        r[A3] = gsp_add(c, r[A3], 1, 0);
    }
    if (!call(c, a.live_bits)) return 1;
    if (!gsp_sub(c, r[A0], 3, 0)) {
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
        r[A2] = rd_long(c, r[A0]);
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
    if (!call(c, a.set_all_buckoffs)) return 1;
    wr_long(c, a.zflip, r[A0] = G::ZFLIP_FOR_SURE);
    if (!sound(c, Snd::CROWD_VICTORY_LOOP)) return 1;
    {
        const Frame f(c);
        if (!set_winner(c)) return 1;
    }
    if (c->n) {
        native::hit(p_no_hits);
        if (!create(c, 0, a.game_over)) return 1;
        return die(c, a.sucide);
    }
    r[A3] = gsp_add(c, gsp_sll(c, r[A3], 5), a.process_ptrs, 0);
    r[A10] = rd_long(c, r[A3]);
    if (two(c, a.p1rounds) || two(c, a.p2rounds)) {
        r[A0] = word(c, a.p1rounds);
        r[A3] = word(c, a.p2rounds) | r[A0];
        if (!gsp_sub(c, r[A3], 2, 0)) {
            if (!call(c, a.is_8_on_1)) return 1;
            if (!c->c) {
                native::hit(p_two_round);
                if (!match_award(c, r[A10], G::TWO_RND_AWD)) return 1;
            }
        }
        if (!call(c, a.calc_time[1])) return 1;
    } else if (!call(c, a.calc_time[0])) return 1;
    if (!call(c, a.is_perfect)) return 1;
    if (c->c) {
        native::hit(p_perfect);
        if (!match_award(c, r[A10], G::PERFECT_AWD)) return 1;
        if (!create(c, G::ADD_INIT_PID, a.perfect)) return 1;
        return sleep_for(c, 55 + 50, a.perfect_wake);
    }
    return sleep_ticks(c, 30, a.np_wake[0]);
}

int not_perfect(gsp_t *c) { return sleep_ticks(c, 30, a.np_wake[0]); }

int match_over_call(gsp_t *c)
{
    if (!sound(c, 27)) return 1;
    if (!call(c, a.match_over_call, {{A0, word(c, c->r[A10] + P::PLYR_SIDE)}})) return 1;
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
    if (!call(c, a.buttons2)) return 1;
    if (!c->z || !--r[A9]) return plates(c);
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
    if (!call(c, a.increment_wins)) return 1;
    if (zero(c, r[A14] = word(c, a.rumble)) && !call(c, a.replace_wins)) return 1;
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
    for (const auto routine : {a.quick_win, a.beat_human, a.comeback, a.accumulate, a.clear_speech})
        if (!call(c, routine)) return 1;
    if (!two(c, a.p1rounds) && !two(c, a.p2rounds)) return not_end(c);
    native::hit(p_last);
    if (!call(c, a.winstreak)) return 1;
    r[A0] = 0;
    c->z = 1;
    wr_long(c, a.ok_to_die, 0);
    if (!create(c, G::AWARD_PID, a.end_awards) || !create(c, G::SOUND_PID, a.right_music)) return 1;
    if (!zero(c, r[A0] = word(c, a.rumble))) return last_round_wait(c);
    return sleep_ticks(c, 1, a.awards_wake);
}

int awards_wait(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_long(c, a.ok_to_die);
    gsp_sub(c, r[A0], 3, 0);
    if (c->n ^ c->v) return sleep_ticks(c, 1, a.awards_wake);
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
    if (!call(c, a.buttons2)) return 1;
    if (c->z && --r[A9]) return sleep_ticks(c, 1, a.wl1_wake);
    r[A0] = 4;
    wr_long(c, a.ok_to_die, 4);
    if (!kill_announcer(c)) return 1;
    r[A0] = 25;
    bool tip = false;
    r[A1] = word(c, a.streaks[0]);
    if (zero(c, r[A1])) r[A1] = word(c, a.streaks[1]);
    if (!zero(c, r[A1])) {
        gsp_modu(c, A0, A1);
        tip = c->z;
    }
    if (!tip) {
        r[A0] = 100;
        r[A1] = word(c, a.match_count);
        gsp_modu(c, A0, A1);
        tip = c->z;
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
    if (!call(c, a.kill_channels)) return 1;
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
        push_process_return(c, a.after_dufus);
        return start_dufus_messages(c);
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
    if (!call(c, a.buttons2)) return 1;
    if (c->z && --r[A9]) return sleep_ticks(c, 1, a.wl2_wake);
    if (!zero(c, r[A0] = rd_long(c, a.boxes_on))) {
        gsp_sub(c, r[A9], 50, 0);
        if (!((c->n ^ c->v) || c->z)) {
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
        humans = !(c->n ^ c->v);
    }
    if (humans) {
        r[A1] = rd_long(c, r[A10] + P::WHOIHIT);
        r[A5] = word(c, r[A1] + P::PLYRNUM);
    } else {
        native::hit(p_cpu_won);
        r[A5] = gsp_sub(c, gsp_srl(c, gsp_sll(c, ~r[A5], 30), 30), 1, 0);
    }
    if (!call(c, a.clear_speech)) return 1;
    r[A1] = word(c, a.current_round);
    r[A3] = 16;
    if (gsp_sub(c, r[A1], 2, 0)) r[A3] = 17;
    if (!call(c, a.sndsnd)) return 1;
    return jsrp_lines(c, false, a.after_close);
}

int screen_closed(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = a.lines_vert;
    wr_long(c, a.which_screen, r[A1]);
    if (!call(c, a.del_class, {{A0, G::CLSNEUT | G::TYPTEXT | G::SUBMES1}})) return 1;
    wr_long(c, a.zflip, r[A0] = G::ZFLIP_POS);
    if (!call(c, a.reset_round[0]) || !call(c, a.reset_round[1])) return 1;
    r[A0] = G::TIMER_PID;
    r[A1] = 0xFFFFFFFFu;
    if (!call(c, a.exists)) return 1;
    if (!c->z) {
        native::hit(p_timer);
        const auto st = gsp_get_st(c);  // PUSHST / DINT / PUSH A13
        const auto a13 = r[A13];
        r[SP] -= 64;
        r[A13] = r[A0];
        const bool ok = call(c, a.update_timer) && call(c, a.pal_getf, {{A0, a.timer_palette}});
        if (!ok) return 1;
        for (const uint32_t digit : {0x20u, 0u}) {
            r[A8] = rd_long(c, r[A13] + M::PDATA + digit);
            wr_word(c, r[A8] + D::OPAL, r[A0]);
        }
        r[SP] += 64;
        r[A13] = a13;
        gsp_set_st(c, st);  // PULL A13 / POPST
    }
    r[A0] = 0;
    c->z = 1;
    wr_word(c, a.damage_mult, 0);
    if (!call_cpp<update_health_sprite>(c, {{A0, 0}}) || !call_cpp<update_health_sprite>(c, {{A0, 1}})) return 1;
    for (const auto routine : {a.scroller, a.skirts, a.background})
        if (!call(c, routine)) return 1;
    if (!create(c, G::SOUND_PID, a.bell)) return 1;
    r[A0] = 1;
    wr_word(c, a.halt, 1);
    return sleep_ticks(c, 1, a.clock_wake[0]);
}

int clock_1(gsp_t *c)
{
    if (!call(c, a.background) || !create(c, G::SKIRT_PID, a.change_skirts)) return 1;
    return sleep_ticks(c, 1, a.clock_wake[1]);
}
int clock_2(gsp_t *c)
{
    if (!call(c, a.background)) return 1;
    return sleep_ticks(c, 1, a.clock_wake[2]);
}
int clock_3(gsp_t *c) { return jsrp_lines(c, true, a.after_open); }
int screen_opened(gsp_t *c)
{
    if (!create(c, G::ANNC_PID, a.do_rounds)) return 1;
    return sleep_for(c, 50, a.clock_wake[3]);
}
int clock_4(gsp_t *c)
{
    if (!call(c, a.vince)) return 1;
    c->r[A0] = 0;
    wr_word(c, a.halt, 0);
    return sleep_for(c, 40, a.clock_wake[4]);
}
int clock_5(gsp_t *c)
{
    auto &r = c->r;
    for (const uint32_t cls : {G::CLSNEUT | G::TYPTEXT | G::SUBMES1, G::CLSNEUT | G::TYPTEXT | G::SUBTXT})
        if (!call(c, a.del_class, {{A0, cls}})) return 1;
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
    r[A3] = word(c, r[A11]);
    if (!call(c, a.sndsnd)) return 1;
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

bool register_lifebar_round_end(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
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
    a.match_winner = s("match_winner");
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
    a.exists = s("EXISTP");
    a.bucking = s("anyone_bucking");
    a.live_bits = s("get_live_bits");
    a.set_all_buckoffs = s("set_all_buckoffs");
    a.sndsnd = s("SNDSND");
    a.calc_time[0] = s("calc_match_time_1");
    a.calc_time[1] = s("calc_match_time_2");
    a.is_8_on_1 = s("is_8_on_1");
    a.match_award = s("match_award");
    a.is_perfect = s("is_perfect");
    a.match_over_call = s("CALL_MATCH_OVER");
    a.increment_wins = s("increment_wincount");
    a.replace_wins = s("replace_wins");
    a.buttons2 = s("get_all_buttons_cur2");
    a.quick_win = s("is_it_a_really_quick_win");
    a.beat_human = s("give_award_if_opponent_is_human");
    a.comeback = s("check_for_award_for_big_comeback");
    a.accumulate = s("accumulate_awards");
    a.clear_speech = s("CLEAR_SPEECH_REPEAT");
    a.winstreak = s("check_for_award_for_winstreak");
    a.kill_channels = s("KILL_ALL_CHANNELS");
    a.del_class = s("obj_del1c");
    a.reset_round[0] = s("reset_for_round");
    a.reset_round[1] = s("reset_for_round2");
    a.update_timer = s("update_timer");
    a.pal_getf = s("pal_getf");
    a.scroller = s("init_scroller");
    a.skirts = s("INIT_SKIRTS");
    a.background = s("BGND_UD1");
    a.vince = s("VINCE_START_ROUND2_3");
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
    a.set_initial_lines = s("SET_INITIAL_LINES");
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
        {s("OPEN_VERT_SCREEN_LINE"), [](gsp_t *c) { return lines_start(c, true); }},
        {s("CLOSE_VERT_SCREEN_LINE"), [](gsp_t *c) { return lines_start(c, false); }},
        {a.open_wake[0], [](gsp_t *c) { return line_slept(c, true); }},
        {a.close_wake[0], [](gsp_t *c) { return line_slept(c, false); }},
        {a.open_wake[1], [](gsp_t *c) { return lines_done(c, true); }},
        {a.close_wake[1], [](gsp_t *c) { return lines_done(c, false); }},
        {s("set_winner"), [](gsp_t *c) { return set_winner(c) && !c->stop ? returns(c) : 1; }},
    };
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register(address, 1, fn, "end of round")) {
            error = "cannot register the end of the round";
            return false;
        }
    return true;
}
}  // namespace wwf::game
