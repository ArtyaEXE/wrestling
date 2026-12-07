// WRESTLE.ASM switch queue and player start buttons, AUDIT.ASM coin drop timer.
#include "game/lifebar.h"
#include "game/cabinet_input.h"
#include "game/audio_state.h"
#include "game/cmos.h"
#include "game/lockup.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "game/mproc.h"
#include "game/award_icons.h"
#include "game/announcer_queue.h"
#include "game/player_hints.h"
#include "game/progress_ladder.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t cursor, end, free, active, sleep, state, players, suicide;
} cabinet;
struct SwitchTask {
    uint32_t pid, start;
};
std::array<SwitchTask, 32> switch_tasks;
native::Probe popped("switch_unstack: an event"), created("switch_unstack: a process"),
              empty("switch_unstack: empty"), exhausted("switch_unstack: no free process"), ignored("switch_unstack: no handler"),
              coinTick("COIN_LOOP: a tick"), joined("plyr_strtb: a player joins"),
              alreadyIn("plyr_strtb: the player is in already");
LockupHandlers start_lockup;

struct {
    uint32_t flags, counter, mode, fraction, sound_enable;
    uint32_t sound, audit, pricing, add_credit, wake;
} coin;

int wait_for_coin(gsp_t *c) { return sleep(c, cabinet.sleep, 1, coin.wake); }

int finish_credit(gsp_t *c)
{
    if (!call_cpp<redraw_credit_panel>(c)) return 1;
    if (!rd_word(c, cabinet.players) && rd_word(c, cabinet.state) == eq::game::INAMODE)
        return start_credit_screen(c);
    return die(c, cabinet.suicide);
}

bool count_coin(gsp_t *c)
{
    uint32_t counter = coin.counter, clicks = 1;
    const auto mode = rd_word(c, coin.mode);
    if (mode == 1) {
        if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJTOTALIZER}})) return false;
        if (c->r[A0]) {
            if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJTOTALIZER + c->r[A11]}})) return false;
            clicks = c->r[A0];
        } else {
            if (!call(c, coin.pricing)) return false;
            // MENU.EQU: twelve adjustment words precede the chute values (CS_LVAL).
            c->r[A11] = (c->r[A11] - 1) * 16;
            clicks = rd_word(c, c->r[A6] + 12 * 16 + c->r[A11]);
            if (!clicks) clicks = 1;
        }
    } else if (mode != 2 && c->r[A11] != eq::audit::AUDLCOIN) {
        if (c->r[A11] != eq::audit::AUDRCOIN) return true;
        counter += 8;
    }
    c->st_rest &= ~GSP_ST_IE;
    write_raw(c, counter, 8, (read_raw(c, counter, 8) + clicks) & 0xff);
    c->st_rest |= GSP_ST_IE;
    return true;
}

int check_coin(gsp_t *c)
{
    native::hit(coinTick);
    const auto timer = read_raw(c, c->r[A10], 8);
    if (timer && timer < 128) return wait_for_coin(c);
    if (find_other_process(c, eq::game::SLAM_PID, 0xFFFF) != 0) return die(c, cabinet.suicide);
    write_audio_word(c, coin.sound_enable, &audio::Commentary::suppressed, 0);
    if (!call(c, coin.sound)) return 1;
    wr_word(c, coin.fraction, 120);
    if (!call(c, coin.audit, {{A0, c->r[A11]}}) || !count_coin(c)) return 1;
    if (!c->r[A8]) return die(c, cabinet.suicide);
    if (!call(c, coin.add_credit) || !call_cpp<select_cmos_page>(c)) return 1;
    return finish_credit(c);
}

template<uint32_t Adjustment, uint32_t Byte, uint32_t Audit>
int coin_edge(gsp_t *c)
{
    c->r[A8] = Adjustment;
    c->r[A10] = coin.flags + Byte * 8;
    c->r[A11] = Audit;
    if (static_cast<int32_t>(rd_word(c, cabinet.state)) < 0) return die(c, cabinet.suicide);
    if (!call_cpp<read_adjustment>(c, {{A0, Adjustment}})) return 1;
    c->r[A8] = c->r[A0];
    if (!c->r[A8]) return die(c, cabinet.suicide);
    if (find_other_process(c, eq::game::SLAM_PID, 0xFFFF) != 0) return die(c, cabinet.suicide);
    set_process_id(c, c->r[A13], eq::game::LC_PID);
    if (read_raw(c, c->r[A10], 8)) return die(c, cabinet.suicide);
    write_raw(c, c->r[A10], 8, 5);
    return wait_for_coin(c);
}

struct {
    uint32_t wins[2], drone_wins[2], awards[2], initials, processes, timers, old_status;
    uint32_t pay_start, pay_continue, bad_audit, game_loop, interrupt;
    uint32_t waiting, robo, no_pin, belt, matches, starts, game_time, sky;
    uint32_t regular, invalid_state;
    bool free_play_entry;
} start;

bool reset_player(gsp_t *c, unsigned player)
{
    const auto wins = start.wins[player], initials = start.initials + player * 48, proc = start.processes + player * 32;
    const auto timer = start.timers + player * 32, drones = start.drone_wins[player];
    if (!call_cpp<reset_streak_awards>(c, {{A0, wins}, {A1, initials}, {A2, proc}, {A3, timer}, {A4, drones},
                                     {A14, start.awards[player]}}, 2)) return false;
    reset_fighter_hints(c, player);
    if (!call_cpp<clear_icon_total>(c, {{A0, player}}, 3)) return false;
    c->r[A8] = player;
    wr_word(c, wins, 0);
    wr_long(c, initials, 0);
    set_wrestler_at_slot(c, proc, 0);
    wr_long(c, timer, 0);
    if (static_cast<int32_t>(rd_word(c, drones)) >= 0) wr_word(c, drones, 0);
    return true;
}

bool reset_sound(gsp_t *c)
{
    if (!call_cpp<stop_sound_channels>(c)) return false;
    reset_voice_queue(c);
    return true;
}

bool admit_player(gsp_t *c, uint32_t cabinet_payment)
{
    if (!start.free_play_entry) return call(c, cabinet_payment);
    const Frame entry(c);
    push_word(c, c->r[A0]);
    push_word(c, c->r[A1]);
    if (!call_cpp<redraw_credit_panel>(c)) return false;
    c->r[A1] = pop_word(c);
    c->r[A0] = pop_word(c);
    return true;
}

bool pay_new_start(gsp_t *c)
{
    increment_game_counter(c, eq::audit::AUD_TOTSTARTS, start.bad_audit);
    return admit_player(c, start.pay_start);
}

bool begin_match(gsp_t *c, uint32_t state)
{
    if (state == eq::game::INAMODE) {
        wr_word(c, start.waiting, 0);
        wr_word(c, start.old_status, 0);
        if (!call_cpp<init_ladder_table>(c)) return false;
    }
    wr_word(c, start.robo, 25);
    wr_word(c, start.no_pin, 1);
    wr_word(c, start.belt, 1);
    increment_game_counter(c, eq::audit::AUD_PRESTARTS, start.bad_audit);
    if (!pay_new_start(c) || !reset_sound(c) ||
        !call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJVOLUME}})) return false;
    if (!apply_master_volume(c, c->r[A0] <= 255 ? c->r[A0] : 28u)) return false;
    wr_word(c, start.matches, 0);
    return create(c, 0, start.game_loop);
}

int finish_start(gsp_t *c, unsigned player)
{
    const auto mask = 1u << player;
    wr_word(c, cabinet.players, rd_word(c, cabinet.players) | mask);
    wr_word(c, start.starts, rd_word(c, start.starts) | mask);
    wr_word(c, start.game_time, 0);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x49}})) return 1;
    wr_word(c, start.sky, 0);
    wr_word(c, start.bad_audit, 0);
    for (const auto audit : {eq::audit::AUD_WINSTREAK, eq::audit::AUD_PINSPEED, eq::audit::AUD_BEATEN})
        store_game_counter(c, audit, 0, 0);
    return die(c, cabinet.suicide);
}

bool log_invalid_start(gsp_t *c, uint32_t state, uint32_t expected, uint32_t resume)
{
    // LOCKUP is TRAP 29. The diagnostic handler reads the saved flags and original return address.
    c->r[A0] = state;
    gsp_sub(c, state, expected, 0);
    return try_complete_lockup(c, start_lockup, resume) || run_legacy_lockup(c, resume);
}

template<unsigned Player>
int start_pressed(gsp_t *c)
{
    c->r[A8] = Player;
    auto state = rd_word(c, cabinet.state);
    if (static_cast<int32_t>(state) < 0 || state == eq::game::INPARTY) return die(c, cabinet.suicide);
    const auto mask = 1u << Player;
    if (rd_word(c, cabinet.players) & mask) {
        native::hit(alreadyIn);
        return die(c, cabinet.suicide);
    }
    native::hit(joined);
    if (!reset_player(c, Player)) return 1;
    c->r[A14] = rd_word(c, start.old_status);
    const bool buyin = (c->r[A14] & mask) != 0;
    const bool continuing = buyin && state == eq::game::INSELECT;
    if (!continuing) {
        if (buyin && !log_invalid_start(c, state, eq::game::INSELECT, start.regular)) return 1;
        bool short_of_credits = false;
        if (!call_cpp<can_start_short>(c, {}, 1, &short_of_credits)) return 1;
        if (short_of_credits) return die(c, cabinet.suicide);
        state = rd_word(c, cabinet.state);
    }
    switch (state) {
    case eq::game::INAMODE:
    case eq::game::INGAMEOVER:
        if (!begin_match(c, state)) return 1;
        break;
    case eq::game::INSELECT:
        if (find_other_process(c, eq::game::HI_INPUT_PID + Player, ~0u)) return die(c, cabinet.suicide);
        if (continuing) {
            bool short_of_credits = false;
            if (!call_cpp<can_continue_short>(c, {}, 1, &short_of_credits)) return 1;
            if (short_of_credits) return die(c, cabinet.suicide);
            if (!admit_player(c, start.pay_continue)) return 1;
            increment_game_counter(c, eq::audit::AUD_CONTTAKN, start.bad_audit);
        } else if (!pay_new_start(c)) return 1;
        break;
    case eq::game::INPREGAME2:
    case eq::game::INGAME:
        if (!pay_new_start(c) || !create(c, 0, start.interrupt)) return 1;
        break;
    case eq::game::INPREGAME:
        if (!pay_new_start(c) || !create(c, 0, start.game_loop) ||
            !call_sound_word(c, 0) || !reset_sound(c) || !call_sound_word(c, 11)) return 1;
        wr_word(c, start.waiting, 0);
        break;
    default:
        if (!log_invalid_start(c, state, eq::game::INGAME, start.invalid_state)) return 1;
        return die(c, cabinet.suicide);
    }
    return finish_start(c, Player);
}
} // namespace

bool drain_switch_events(gsp_t *c)
{
    for (;;) {
        const auto cursor = rd_long(c, cabinet.cursor);
        if (cursor == cabinet.end) {
            native::hit(empty);
            return true;
        }
        if (!rd_long(c, cabinet.free)) {
            native::hit(exhausted);
            return true;
        }
        native::hit(popped);
        const auto number = rd_word(c, cursor) & 31u;
        wr_long(c, cabinet.cursor, cursor + 16);
        const auto [pid, entry] = switch_tasks[number];
        if (!pid) {
            native::hit(ignored);
            continue;
        }
        native::hit(created);
        c->r[A13] = cabinet.active;
        if (!create(c, c->fe[0] ? gsp_sext(pid, 16) : pid, entry)) return false;
    }
}

void bind_switch_events(const Symbols &s)
{
    cabinet = {s("swstack_p"), s("swstacktop"), s("FREE"), s("ACTIVE"), s("PRCSLP"),
               s("GAMSTATE"), s("PSTATUS"), s("SUCIDE")};
    // The T-unit's switch numbers are shared with the switch sampler.
    namespace G = eq::game;
    switch_tasks = {};
    switch_tasks[16] = {G::LC_PID, s("LCOIN")};
    switch_tasks[17] = {G::RC_PID, s("RCOIN")};
    switch_tasks[18] = {G::PSWPID, s("plyr_strtb1")};
    switch_tasks[19] = {G::SLAM_PID, s("SLAM_SW")};
    switch_tasks[20] = {G::DIAG_PID, s("DIAG")};
    switch_tasks[21] = {G::PSWPID, s("plyr_strtb2")};
    switch_tasks[22] = {G::DIAG_PID, s("SERVICE")};
    switch_tasks[23] = {G::CC_PID, s("CCOIN")};
    switch_tasks[24] = {G::CC_PID, s("XCOIN")};
    switch_tasks[27] = switch_tasks[28] = {G::VOLBTN_PID, s("VOLBTN_PRESS")};
    switch_tasks[31] = {G::CC_PID, s("DBV")};
}

bool register_cabinet_input(const SymbolLookup &sym, std::string &error, bool free_play_entry)
{
    const Symbols s{sym, error};
    bind_award_totals(s);
    bind_player_hints(s);
    bind_voice_queue(s);
    bind_ladder_table(s);
    bind_credit_panel(s);
    bind_sound_effects(s);
    bind_process_lists(s);
    bind_switch_events(s);
    start_lockup = bind_lockup(s);
    coin = {s("C_FLAGS"), s("COINCNTR"), s("COUNTER_MODE"), s("C_FRAC"), s("SOUNDSUP"),
            s("getcoin"), s("AUD1"), s("GET_CSPT"), s("ADJUST_CREDITS"),
            s("AUDIT::COIN_LOOP.wake")};
    start = {{s("p1winstreak"), s("p2winstreak")}, {s("p1winstreakd"), s("p2winstreakd")},
             {s("p1ws_award"), s("p2ws_award")}, s("entered_inits"), s("process_ptrs"), s("MATCH_TIMERS"),
             s("OLD_PSTATUS"),
             s("P_START"), s("P_CONT"), s("BAD_AUD"), s("game_loop"),
             s("game_interrupt"), s("are_we_waiting_f"), s("robo_icon_trigger"),
             s("no_pin_check"), s("belt_ask"), s("match_cnt"), s("PSTARTS"), s("THIS_GAME_TIME"),
             s("IRQSKYE"), s("__blk300#reg"), s("__blk300#start_from_midgame") - 32, free_play_entry};
    // After the second LOCKUP the original branches to #die, one JRUC before #start_from_midgame.
    if (error.empty() && start.invalid_state != start.regular + 0x1d0) error = "unexpected player start trap layout";
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("switch_unstack"), [](gsp_t *c) { return drain_switch_events(c) ? returns(c) : 1; }, "switch_unstack"},
        {s("LCOIN"), coin_edge<eq::audit::ADJLMULT, 0, eq::audit::AUDLCOIN>, "left coin"},
        {s("RCOIN"), coin_edge<eq::audit::ADJRMULT, 1, eq::audit::AUDRCOIN>, "right coin"},
        {s("CCOIN"), coin_edge<eq::audit::ADJCMULT, 2, eq::audit::AUDCCOIN>, "center coin"},
        {s("XCOIN"), coin_edge<eq::audit::ADJXMULT, 3, eq::audit::AUDXCOIN>, "fourth coin"},
        {s("DBV"), coin_edge<eq::audit::ADJDBVMULT, 4, eq::audit::AUD_DBV>, "bill validator"},
        {coin.wake, check_coin, "coin debounce"}, {s("CREDSP"), finish_credit, "credit display"}
    };
    const auto p1 = s("plyr_strtb1"), p2 = s("plyr_strtb2");
    if (!error.empty()) return false;
    if (!register_native_entry(p1, start_pressed<0>, "plyr_strtb1") ||
        !register_native_entry(p2, start_pressed<1>, "plyr_strtb2")) {
        error = "cannot register player Start handlers";
        return false;
    }
    for (const auto &[addr, fn, name] : entries) {
        if (!register_native(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
