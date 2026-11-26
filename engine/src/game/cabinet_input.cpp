// WRESTLE.ASM switch queue and player start buttons, AUDIT.ASM coin drop timer.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t cursor, end, free, table, active, getprc, sleep, state, players, suicide;
} cabinet;
native::Probe popped("switch_unstack: an event"), created("switch_unstack: a process"),
              empty("switch_unstack: empty"), exhausted("switch_unstack: no free process"), ignored("switch_unstack: no handler"),
              coinTick("COIN_LOOP: a tick"), joined("plyr_strtb: a player joins"),
              alreadyIn("plyr_strtb: the player is in already");

int drain_switches(gsp_t *c)
{
    for (;;) {
        const auto cursor = rd_long(c, cabinet.cursor);
        if (cursor == cabinet.end) {
            native::hit(empty);
            return returns(c);
        }
        if (!rd_long(c, cabinet.free)) {
            native::hit(exhausted);
            return returns(c);
        }
        native::hit(popped);
        const auto number = rd_word(c, cursor) & 31u;
        wr_long(c, cabinet.cursor, cursor + 16);
        const auto record = cabinet.table + number * 48u;
        const auto pid = rd_word(c, record);
        if (!pid) {
            native::hit(ignored);
            continue;
        }
        native::hit(created);
        c->r[A13] = cabinet.active;
        // TODO(mproc): GETPRC still has a machine entry.
        if (!create(c, cabinet.getprc, pid, rd_long(c, record + 16))) return 1;
    }
}

struct {
    uint32_t flags, counter, mode, fraction, sound_enable, credit_screen, adjust, slam;
    uint32_t sound, audit, pricing, add_credit, default_page, update_msg, wake;
} coin;

int wait_for_coin(gsp_t *c) { return sleep(c, cabinet.sleep, 1, coin.wake); }

int finish_credit(gsp_t *c)
{
    if (!call(c, coin.update_msg)) return 1;
    if (!rd_word(c, cabinet.players) && rd_word(c, cabinet.state) == eq::game::INAMODE) {
        c->pc = coin.credit_screen; // The coin process becomes the credit-screen process.
        return 1;
    }
    return die(c, cabinet.suicide);
}

bool count_coin(gsp_t *c)
{
    uint32_t counter = coin.counter, clicks = 1;
    const auto mode = rd_word(c, coin.mode);
    if (mode == 1) {
        if (!call(c, coin.adjust, {{A0, eq::audit::ADJTOTALIZER}})) return false;
        if (c->r[A0]) {
            if (!call(c, coin.adjust, {{A0, eq::audit::ADJTOTALIZER + c->r[A11]}})) return false;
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
    gsp_wr(c, counter, 8, (gsp_rd(c, counter, 8) + clicks) & 0xff);
    c->st_rest |= GSP_ST_IE;
    return true;
}

int check_coin(gsp_t *c)
{
    native::hit(coinTick);
    const auto timer = gsp_rd(c, c->r[A10], 8);
    if (timer && timer < 128) return wait_for_coin(c);
    if (!call(c, coin.slam)) return 1;
    if (!c->z) return die(c, cabinet.suicide);
    wr_word(c, coin.sound_enable, 0);
    if (!call(c, coin.sound)) return 1;
    wr_word(c, coin.fraction, 120);
    if (!call(c, coin.audit, {{A0, c->r[A11]}}) || !count_coin(c)) return 1;
    if (!c->r[A8]) return die(c, cabinet.suicide);
    if (!call(c, coin.add_credit) || !call(c, coin.default_page)) return 1;
    return finish_credit(c);
}

template<uint32_t Adjustment, uint32_t Byte, uint32_t Audit>
int coin_edge(gsp_t *c)
{
    c->r[A8] = Adjustment;
    c->r[A10] = coin.flags + Byte * 8;
    c->r[A11] = Audit;
    if (static_cast<int32_t>(rd_word(c, cabinet.state)) < 0) return die(c, cabinet.suicide);
    if (!call(c, coin.adjust, {{A0, Adjustment}})) return 1;
    c->r[A8] = c->r[A0];
    if (!c->r[A8]) return die(c, cabinet.suicide);
    if (!call(c, coin.slam)) return 1;
    if (!c->z) return die(c, cabinet.suicide);
    wr_word(c, c->r[A13] + eq::mproc::PROCID, eq::game::LC_PID);
    if (gsp_rd(c, c->r[A10], 8)) return die(c, cabinet.suicide);
    gsp_wr(c, c->r[A10], 8, 5);
    return wait_for_coin(c);
}

struct {
    uint32_t wins[2], drone_wins[2], awards[2], initials, processes, timers, old_status, reset_awards, reset_msgs, reset_icons;
    uint32_t start_price, continue_price, pay_start, pay_continue, exists, audit, game_loop, interrupt, sound, triple;
    uint32_t kill_channels, reset_voice, volume, init_ladder, waiting, robo, no_pin, belt, matches, starts, game_time, sky, kill_aud;
    uint32_t regular, invalid_state;
} start;

bool reset_player(gsp_t *c, unsigned player)
{
    const auto wins = start.wins[player], initials = start.initials + player * 48, proc = start.processes + player * 32;
    const auto timer = start.timers + player * 32, drones = start.drone_wins[player];
    if (!call(c, start.reset_awards, {{A0, wins}, {A1, initials}, {A2, proc}, {A3, timer}, {A4, drones},
                                     {A14, start.awards[player]}}, 2) ||
        !call(c, start.reset_msgs, {{A0, player}}, 3) || !call(c, start.reset_icons, {{A0, player}}, 3)) return false;
    c->r[A8] = player;
    wr_word(c, wins, 0);
    wr_long(c, initials, 0);
    wr_long(c, proc, 0);
    wr_long(c, timer, 0);
    if (static_cast<int32_t>(rd_word(c, drones)) >= 0) wr_word(c, drones, 0);
    return true;
}

bool reset_sound(gsp_t *c)
{
    return call(c, start.kill_channels) && call(c, start.reset_voice);
}

bool pay_new_start(gsp_t *c)
{
    return call(c, start.audit, {{A0, eq::audit::AUD_TOTSTARTS}}) && call(c, start.pay_start);
}

bool begin_match(gsp_t *c, uint32_t state)
{
    if (state == eq::game::INAMODE) {
        wr_word(c, start.waiting, 0);
        wr_word(c, start.old_status, 0);
        if (!call(c, start.init_ladder)) return false;
    }
    wr_word(c, start.robo, 25);
    wr_word(c, start.no_pin, 1);
    wr_word(c, start.belt, 1);
    if (!call(c, start.audit, {{A0, eq::audit::AUD_PRESTARTS}}) || !pay_new_start(c) || !reset_sound(c) ||
        !call(c, coin.adjust, {{A0, eq::audit::ADJVOLUME}})) return false;
    if (!call(c, start.volume, {{A0, c->r[A0] <= 255 ? c->r[A0] : 28u}})) return false;
    wr_word(c, start.matches, 0);
    return create(c, cabinet.getprc, 0, start.game_loop);
}

int finish_start(gsp_t *c, unsigned player)
{
    const auto mask = 1u << player;
    wr_word(c, cabinet.players, rd_word(c, cabinet.players) | mask);
    wr_word(c, start.starts, rd_word(c, start.starts) | mask);
    wr_word(c, start.game_time, 0);
    if (!call(c, start.triple, {{A0, 0x49}})) return 1;
    wr_word(c, start.sky, 0);
    for (const auto audit : {eq::audit::AUD_WINSTREAK, eq::audit::AUD_PINSPEED, eq::audit::AUD_BEATEN})
        if (!call(c, start.kill_aud, {{A0, audit}})) return 1;
    return die(c, cabinet.suicide);
}

bool log_invalid_start(gsp_t *c, uint32_t state, uint32_t expected, uint32_t resume)
{
    // LOCKUP is TRAP 29. The diagnostic handler reads the saved flags and original return address.
    c->r[A0] = state;
    gsp_sub(c, state, expected, 0);
    gsp_trap(c, 29, resume);
    return gsp_run_until(c, c->pc, resume) != 0;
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
        if (!call(c, start.start_price)) return 1;
        if (c->c) return die(c, cabinet.suicide);
        state = rd_word(c, cabinet.state);
    }
    switch (state) {
    case eq::game::INAMODE:
    case eq::game::INGAMEOVER:
        if (!begin_match(c, state)) return 1;
        break;
    case eq::game::INSELECT:
        if (!call(c, start.exists, {{A0, eq::game::HI_INPUT_PID + Player}, {A1, ~0u}})) return 1;
        if (!c->z) return die(c, cabinet.suicide);
        if (continuing) {
            if (!call(c, start.continue_price)) return 1;
            if (c->c) return die(c, cabinet.suicide);
            if (!call(c, start.pay_continue) || !call(c, start.audit, {{A0, eq::audit::AUD_CONTTAKN}})) return 1;
        } else if (!pay_new_start(c)) return 1;
        break;
    case eq::game::INPREGAME2:
    case eq::game::INGAME:
        if (!pay_new_start(c) || !create(c, cabinet.getprc, 0, start.interrupt)) return 1;
        break;
    case eq::game::INPREGAME:
        if (!pay_new_start(c) || !create(c, cabinet.getprc, 0, start.game_loop) ||
            !call(c, start.sound, {{A3, 0}}) || !reset_sound(c) || !call(c, start.sound, {{A3, 11}})) return 1;
        wr_word(c, start.waiting, 0);
        break;
    default:
        if (!log_invalid_start(c, state, eq::game::INGAME, start.invalid_state)) return 1;
        return die(c, cabinet.suicide);
    }
    return finish_start(c, Player);
}
} // namespace

bool register_cabinet_input(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    cabinet = {s("swstack_p"), s("swstacktop"), s("FREE"), s("switch_t"), s("ACTIVE"), s("GETPRC"), s("PRCSLP"),
               s("GAMSTATE"), s("PSTATUS"), s("SUCIDE")};
    coin = {s("C_FLAGS"), s("COINCNTR"), s("COUNTER_MODE"), s("C_FRAC"), s("SOUNDSUP"), s("CRD_SCRN"),
            s("GET_ADJ"), s("SLAM_P"), s("getcoin"), s("AUD1"), s("GET_CSPT"), s("ADJUST_CREDITS"),
            s("DEF_PAGE"), s("update_credit_msg"), s("AUDIT::COIN_LOOP.wake")};
    start = {{s("p1winstreak"), s("p2winstreak")}, {s("p1winstreakd"), s("p2winstreakd")},
             {s("p1ws_award"), s("p2ws_award")}, s("entered_inits"), s("process_ptrs"), s("MATCH_TIMERS"),
             s("OLD_PSTATUS"), s("rst_winstreak_awards"), s("reset_dufus_msgs"), s("clear_icon_total"),
             s("CR_STRTP"), s("CR_CONTP"), s("P_START"), s("P_CONT"), s("EXISTP"), s("AUD1"), s("game_loop"),
             s("game_interrupt"), s("SNDSND"), s("triple_sound"), s("KILL_ALL_CHANNELS"), s("RESET_VOICE_QUEUE"),
             s("set_volume"), s("INIT_LADDER_TABLE"), s("are_we_waiting_f"), s("robo_icon_trigger"),
             s("no_pin_check"), s("belt_ask"), s("match_cnt"), s("PSTARTS"), s("THIS_GAME_TIME"),
             s("IRQSKYE"), s("KILL_AUD"), s("__blk300#reg"), s("__blk300#start_from_midgame") - 32};
    // After the second LOCKUP the original branches to #die, one JRUC before #start_from_midgame.
    if (error.empty() && start.invalid_state != start.regular + 0x1d0) error = "unexpected player start trap layout";
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("switch_unstack"), drain_switches, "switch_unstack"},
        {s("LCOIN"), coin_edge<eq::audit::ADJLMULT, 0, eq::audit::AUDLCOIN>, "left coin"},
        {s("RCOIN"), coin_edge<eq::audit::ADJRMULT, 1, eq::audit::AUDRCOIN>, "right coin"},
        {s("CCOIN"), coin_edge<eq::audit::ADJCMULT, 2, eq::audit::AUDCCOIN>, "center coin"},
        {s("XCOIN"), coin_edge<eq::audit::ADJXMULT, 3, eq::audit::AUDXCOIN>, "fourth coin"},
        {s("DBV"), coin_edge<eq::audit::ADJDBVMULT, 4, eq::audit::AUD_DBV>, "bill validator"},
        {coin.wake, check_coin, "coin debounce"}, {s("CREDSP"), finish_credit, "credit display"},
        {s("plyr_strtb1"), start_pressed<0>, "plyr_strtb1"}, {s("plyr_strtb2"), start_pressed<1>, "plyr_strtb2"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
