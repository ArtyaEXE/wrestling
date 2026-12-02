// SELECT.ASM: the match time for the pin speed table (calc_match_time_*), Howard's line when initials are entered
// (howard_wins), the wrestler's name called on the select screen, the croutons, and GAME OVER (do_game_over).
#include "game/match_flow.h"
#include "game/award_icons.h"
#include "game/progress_ladder.h"
#include "game/screen_wipe.h"
#include "game/text_render.h"
#include "game/display.h"
#include "game/decimal.h"
#include "game/cmos.h"
#include "game/sound_port.h"
#include "game/announcer_queue.h"
#include "game/game.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;

struct {
    uint32_t match_time, end_time, start_time, timers, speech, is_final, winners, congrats, prcslp, sucide,
        next_queue, current_queue, which_speech, howard_wake, name_wake[3], positions, pictures, rr_loss,
        pstatus, gamstate, after_wipeout, generic, after_generic, objid, lines[2],
        words[2], over_wake[2], fade, fraction, attract;
} a;

native::Probe time_drone("calc_match_time_2: a drone"), time_slow("calc_match_time_2: too slow for the table"),
    time_stored("STORE_MATCH_TIME"), howard("howard_wins"), howard_busy("howard_wins: Howard talking"),
    howard_final("howard_wins: the last match"), name("call_wrestler_name"), name_queue("call_wrestler_name: queue busy"),
    croutons("display_croutons"), beaten("THIS_GAME_IS_BEATEN"), over("do_game_over"),
    bad_volume("do_game_over: volume adjustment out of range");

uint32_t ld(gsp_t *c, uint32_t at) { return gsp_ld(c, at, 1); }

// work_out_match_time: a0 the old reckoning (match_time, BCD), a1 the round's hundredths of a second.
bool match_time(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = ld(c, a.match_time);
    r[A1] = r[A4];
    r[A4] = gsp_srl(c, r[A4], 8);
    r[A1] = gsp_srl(c, gsp_sll(c, r[A1], 24), 12);
    r[A4] |= r[A1];
    r[A5] = rd_word(c, a.match_time + 0x20) & 0xFFFF;
    r[A0] = 100;
    r[A5] = gsp_srl(c, r[A5] * 100, 16);
    r[A0] = r[A5];
    if (!call_cpp<pack_decimal>(c)) return false;
    r[A0] |= r[A4];
    if (!call_cpp<unpack_decimal>(c)) return false;
    r[A14] = rd_word(c, a.start_time);
    r[A1] = gsp_sub(c, rd_word(c, a.end_time), r[A14], 0);
    r[A14] = (100 << 8) / 55;
    r[A1] = gsp_srl(c, r[A1] * r[A14], 8);
    return true;
}

// STORE_MATCH_TIME: a1 the time of the player of a10's side (not a drone's).
void store_time(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, r[A10] + P::PLYR_SIDE);
    gsp_sub(c, r[A0], 2, 0);
    if (!(c->n ^ c->v)) {
        native::hit(time_drone);
        return;
    }
    native::hit(time_stored);
    gsp_st(c, a.timers + (r[A0] << 5), 1, r[A1]);
}

} // namespace

bool store_round_time(gsp_t *c)
{
    {
        const Frame f(c);
        if (!match_time(c)) return false;
    }
    store_time(c);
    return true;
}

// calc_match_time_2: the player's time so far plus this round, BCD for the table (-1 if 50000 or more).
bool store_total_match_time(gsp_t *c)
{
    auto &r = c->r;
    {
        const Frame f(c);
        if (!match_time(c)) return false;
    }
    r[A0] = rd_word(c, r[A10] + P::PLYRNUM);
    gsp_sub(c, r[A0], 2, 0);
    if (!(c->n ^ c->v)) {
        native::hit(time_drone);
        return true;
    }
    r[A0] = gsp_add(c, ld(c, a.timers + (r[A0] << 5)), r[A1], 0);
    gsp_sub(c, r[A0], 50000, 0);
    if (!(c->n ^ c->v) || (r[A0] >> 31)) {
        native::hit(time_slow);
        r[A1] = 0xFFFFFFFFu;
    } else {
        if (!call_cpp<pack_decimal>(c)) return false;
        r[A1] = r[A0];
    }
    store_time(c);
    return true;
}

namespace {
// howard_wins (a process): Howard's line (the last match: congratulations), unless he is talking.
int howard_wins(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, a.speech);
    if (r[A0] == 2) {
        native::hit(howard_busy);
        return die(c, a.sucide);
    }
    native::hit(howard);
    r[A2] = a.winners;
    if (!call(c, a.is_final)) return 1;
    if (c->c) {
        native::hit(howard_final);
        r[A2] = a.congrats;
    }
    r[A0] = 2;
    {
        const Frame f(c);
        rndrng0(c);
    }
    r[A0] = rd_word(c, (r[A0] << 4) + r[A2]);
    if (!call_cpp<add_voice>(c)) return 1;
    r[A0] = 2;
    wr_word(c, a.speech, 2);
    return sleep(c, a.prcslp, 80, a.howard_wake);
}

int speech_done(gsp_t *c)
{
    c->r[A0] = 0;
    wr_word(c, a.speech, 0);
    return die(c, a.sucide);
}

// call_wrestler_name (a process, a8 his WHICH_SPEECH entry): after 20 ticks and when no speech is going, his name.
int name_start(gsp_t *c)
{
    native::hit(name);
    return sleep(c, a.prcslp, 20, a.name_wake[0]);
}
int name_wait(gsp_t *c)
{
    return sleep(c, a.prcslp, 1, a.name_wake[1]);
}
int name_check(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_word(c, a.speech);
    if (r[A0]) return name_wait(c);
    r[A1] = ld(c, a.next_queue);
    r[A2] = ld(c, a.current_queue);
    if (r[A1] != r[A2]) {
        native::hit(name_queue);
        return die(c, a.sucide);
    }
    r[A0] = 1;
    wr_word(c, a.speech, 1);
    r[A9] = (rd_word(c, r[A8]) << 5) + a.which_speech;
    r[A0] = rd_word(c, r[A9]);
    if (!call_cpp<add_voice>(c)) return 1;
    return sleep(c, a.prcslp, rd_word(c, r[A8] + 0x10), a.name_wake[2]);
}

// display_croutons (a process): the select screen's croutons, then DIE.
int show_croutons(gsp_t *c)
{
    auto &r = c->r;
    native::hit(croutons);
    r[A0] = rd_word(c, a.pstatus);
    r[A9] = a.positions;
    r[A10] = a.pictures;
    r[A0] = rd_word(c, r[A9]);
    r[A9] += 16;
    do {
        r[A1] = rd_word(c, r[A9]);
        r[A9] += 16;
        r[A0] <<= 16;
        r[A1] <<= 16;
        r[A2] = ld(c, r[A10]);
        r[A10] += 32;
        if (!call_cpp<begin_world_object>(c, {{A3, 4}, {A4, eq::sys::DMAWNZ}, {A5, G::CLSNEUT}, {A6, 0}, {A7, 0}}))
            return 1;
        r[A0] = rd_word(c, r[A9]);
        r[A9] += 16;
        set_result_flags(c, r[A0]);
    } while (!c->z);
    return die(c, a.sucide);
}

// do_game_over: the ladder cleared, GAME OVER on a wiped screen (WIPEOUT, JSRP GENERIC_DISPLAY), the music
// faded, then attract mode.
int game_over(gsp_t *c)
{
    auto &r = c->r;
    native::hit(over);
    if (!call_cpp<init_ladder_table>(c)) return 1;
    r[A14] = 0;
    wr_word(c, a.rr_loss, 0);
    wr_word(c, a.pstatus, 0);
    r[A14] = G::INGAMEOVER;
    wr_word(c, a.gamstate, r[A14]);
    r[A14] = G::GAMEOVER_PID;
    wr_word(c, r[A13] + eq::mproc::PROCID, r[A14]);
    if (!set_game_display_blank(c, true)) return 1;
    return begin_screen_wipe(c, WipeCaller::game_over);
}

int game_over_wiped(gsp_t *c)
{
    push_process_return(c, a.after_generic);
    c->pc = a.generic;
    return start_game_over_backdrop(c);
}

int game_over_shown(gsp_t *c)
{
    auto &r = c->r;
    for (int i = 0; i < 2; ++i) {
        if (!call_cpp<setup_message>(c, {{A2, a.lines[i]}})) return 1;
        r[A0] = G::CLSNEUT | G::TYPTEXT | G::SUBMES1;
        wr_word(c, a.objid, r[A0]);
        r[A4] = a.words[i];
        if (!call_cpp<print_centered_text>(c)) return 1;
    }
    return sleep(c, a.prcslp, 1, a.over_wake[0]);
}

int game_over_fade(gsp_t *c)
{
    auto &r = c->r;
    r[A11] = 0xFFFFFFFFu;
    r[A8] = 100;
    if (!create(c, G::FADE_PID, a.fade) || !set_game_display_blank(c, false)) return 1;
    return sleep(c, a.prcslp, eq::display::TSEC * 4, a.over_wake[1]);
}

int game_over_end(gsp_t *c)
{
    auto &r = c->r;
    finish_credit_session(c, a.fraction);
    r[A0] = G::AMODE_PID;
    wr_word(c, r[A13] + eq::mproc::PROCID, r[A0]);
    r[A3] = 0;
    if (!call_cpp<send_sound_word>(c) || !call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return 1;
    gsp_sub(c, r[A0], 0, 0);
    bool bad = c->n ^ c->v;
    if (!bad) {
        gsp_sub(c, r[A0], 255, 0);
        bad = !c->z && !(c->n ^ c->v);
    }
    if (bad) {
        native::hit(bad_volume);
        r[A0] = 28;
    }
    if (!apply_master_volume(c, r[A0])) return 1;
    for (uint32_t player : {0u, 1u}) {
        r[A8] = player;
        if (!call_cpp<clear_icon_total>(c)) return 1;
    }
    c->pc = a.attract;
    return enter_attract_mode(c);
}

// THIS_GAME_IS_BEATEN: game over (the ladder beaten).
int game_beaten(gsp_t *c)
{
    auto &r = c->r;
    native::hit(beaten);
    r[A0] = 0;
    wr_word(c, a.pstatus, 0);
    r[A14] = G::INGAMEOVER;
    wr_word(c, a.gamstate, r[A14]);
    r[A14] = G::GAMEOVER_PID;
    wr_word(c, r[A13] + eq::mproc::PROCID, r[A14]);
    return game_over(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
} // namespace

int finish_game_over_backdrop(gsp_t *c, uint32_t parent)
{
    c->pc = parent;
    if (parent == a.after_generic && parent) {
        const auto *entry = gsp_native_find_entry(parent);
        if (entry && entry->fn == game_over_shown) return game_over_shown(c);
    }
    return 1;
}

int start_game_over(gsp_t *c)
{
    const auto *entry = gsp_native_find_entry(c->pc);
    return entry && entry->fn == game_over ? game_over(c) : 1;
}

int finish_championship(gsp_t *c)
{
    const auto *entry = gsp_native_find_entry(c->pc);
    return entry && entry->fn == game_beaten ? game_beaten(c) : 1;
}

void bind_round_times(const Symbols &s)
{
    a.match_time = s("match_time");
    a.end_time = s("round_end_time");
    a.start_time = s("round_start_time");
    a.timers = s("MATCH_TIMERS");
}

bool register_select_misc(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_text_render(s);
    bind_object_lists(s);
    bind_process_lists(s);
    bind_round_times(s);
    a.speech = s("SPEECH_STARTED");
    a.is_final = s("is_final_match");
    a.winners = s("NORMAL_WINNERS");
    a.congrats = s("SPECIAL_CONGRATS");
    bind_voice_queue(s);
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.next_queue = s("NEXT_ANN_QUEUE");
    a.current_queue = s("CURRENT_ANN_QUEUE");
    a.which_speech = s("WHICH_SPEECH");
    a.howard_wake = s("SELECT::NOT_LAST_MATCH.wake");
    a.name_wake[0] = s("SELECT::call_wrestler_name.wake");
    a.name_wake[1] = s("SELECT::__blk199.wait.wake1");
    a.name_wake[2] = s("SELECT::__blk199.wait.wake2");
    a.positions = s("crouton_pos_table");
    a.pictures = s("__blk199#crouton_pic_table");
    bind_ladder_table(s);
    a.rr_loss = s("rr_loss");
    a.pstatus = s("PSTATUS");
    a.gamstate = s("GAMSTATE");
    bind_screen_wipe(s, WipeCaller::game_over, "do_game_over", "SELECT::do_game_over.after_wipeout", game_over_wiped);
    a.after_wipeout = s("SELECT::do_game_over.after_wipeout");
    a.generic = s("GENERIC_DISPLAY");
    a.attract = s("attract_mode");
    a.after_generic = s("SELECT::do_game_over.after_generic_display");
    a.objid = s("mess_objid");
    a.lines[0] = s("SELECT::LN1b_setup");
    a.lines[1] = s("SELECT::LN2b_setup");
    a.words[0] = s("__blk260#str_game");
    a.words[1] = s("__blk260#str_over");
    a.over_wake[0] = s("SELECT::do_game_over.wake1");
    a.over_wake[1] = s("SELECT::do_game_over.wake2");
    a.fade = s("FADE_MASTER_VOL");
    a.fraction = s("C_FRAC");
    bind_award_totals(s);
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("calc_match_time_1"), entry<store_round_time>},
        {s("calc_match_time_2"), entry<store_total_match_time>},
        {s("work_out_match_time"), entry<match_time>},
        {s("STORE_MATCH_TIME"), [](gsp_t *c) { store_time(c); return returns(c); }},
        {s("howard_wins"), howard_wins},
        {a.howard_wake, speech_done},
        {s("THIS_GAME_IS_BEATEN"), game_beaten},
        {s("do_game_over"), game_over},
        {a.after_wipeout, game_over_wiped},
        {a.after_generic, game_over_shown},
        {a.over_wake[0], game_over_fade},
        {a.over_wake[1], game_over_end},
    };
    const std::pair<uint32_t, gsp_native_fn> selection_processes[] = {
        {s("display_croutons"), show_croutons}, {s("call_wrestler_name"), name_start},
        {a.name_wake[0], name_wait}, {a.name_wake[1], name_check}, {a.name_wake[2], speech_done}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : selection_processes)
        if (!gsp_native_register_entry(address, fn, "select: portraits and wrestler name")) {
            error = "cannot register selection processes";
            return false;
        }
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register_entry(address, fn, "select")) {
            error = "cannot register the select screen's routines";
            return false;
        }
    return true;
}
} // namespace wwf::game
