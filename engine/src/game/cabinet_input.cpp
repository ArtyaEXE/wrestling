// WRESTLE.ASM switch queue and player start buttons, AUDIT.ASM coin drop timer.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t cursor, end, free, table, active, getprc, sleep, state, players, suicide;
} cabinet;
constexpr uint32_t kJoin = 0xff81dcb0u;
native::Probe popped("switch_unstack: an event"), created("switch_unstack: a process"),
              empty("switch_unstack: empty"), exhausted("switch_unstack: no free process"), ignored("switch_unstack: no handler"),
              coinTick("COIN_LOOP: a tick"), joined("plyr_strtb: a player joins (the original)"),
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

template<unsigned Player>
int start_pressed(gsp_t *c)
{
    c->r[A8] = Player;
    c->r[A0] = native::mov_ld(c, cabinet.state, 0);
    if (c->n || gsp_sub(c, c->r[A0], eq::game::INPARTY, 0) == 0) return die(c, cabinet.suicide);
    c->r[A14] = native::mov_ld(c, cabinet.players, 0);
    c->z = (c->r[A14] & (1u << Player)) == 0;
    if (c->z) {
        native::hit(joined);
        return native::continue_original(c, kJoin);
    }
    native::hit(alreadyIn);
    return die(c, cabinet.suicide);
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
