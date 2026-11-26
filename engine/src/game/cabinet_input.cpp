// WRESTLE.ASM switch queue and player start buttons, AUDIT.ASM coin drop timer.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t cursor, end, free, table, active, getprc, sleep, state, players, suicide;
} cabinet;
constexpr uint32_t kCoinWake = 0xff904bb0u, kCredit = 0xff904bd0u, kJoin = 0xff81dcb0u;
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

int wait_for_coin(gsp_t *c) { return sleep(c, cabinet.sleep, 1, kCoinWake); }

int check_coin(gsp_t *c)
{
    native::hit(coinTick);
    c->r[A0] = native::mov(c, gsp_sext(gsp_rd(c, c->r[A10], 8), 8));
    return native::is_gt(c) ? wait_for_coin(c) : native::continue_original(c, kCredit);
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
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("switch_unstack"), drain_switches, "switch_unstack"},
        {s("COIN_LOOP"), wait_for_coin, "COIN_LOOP"}, {kCoinWake, check_coin, "COIN_LOOP: timer"},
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
