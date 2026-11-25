// WRESTLE.ASM switch queue and player start buttons, AUDIT.ASM coin drop timer.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t cursor, end, free, table, active, getprc, sleep, state, players, suicide;
} cabinet;
constexpr uint32_t kQueueHasEvent = 0xff81d360u, kProcessCreated = 0xff81d4f0u;
constexpr uint32_t kCoinWake = 0xff904bb0u, kCredit = 0xff904bd0u, kJoin = 0xff81dcb0u;
native::Probe popped("switch_unstack: an event"), created("switch_unstack: a process"),
              empty("switch_unstack: empty"), exhausted("switch_unstack: no free process"), ignored("switch_unstack: no handler"),
              coinTick("COIN_LOOP: a tick"), joined("plyr_strtb: a player joins (the original)"),
              alreadyIn("plyr_strtb: the player is in already");

template<bool HasEvent>
int drain_switches(gsp_t *c)
{
    bool known = HasEvent;
    for (;;) {
        if (!known) {
            c->r[A3] = native::mov_ld(c, cabinet.cursor, 1);
            if (gsp_sub(c, c->r[A3], cabinet.end, 0) == 0) {
                native::hit(empty);
                return returns(c);
            }
        }
        known = false;
        c->r[A0] = native::mov_ld(c, cabinet.free, 1);
        if (!c->r[A0]) {
            native::hit(exhausted);
            return returns(c);
        }
        native::hit(popped);
        const auto number = rd_word(c, c->r[A3]) & 31u;
        c->r[A3] += c->fs[0];
        gsp_st(c, cabinet.cursor, 1, c->r[A3]);
        // A switch table record holds a 16-bit process id followed by a 32-bit handler.
        c->r[A0] = number * 16u;
        c->r[A2] = gsp_add(c, 3 * c->r[A0], cabinet.table, 0);
        c->r[A1] = native::mov_ld(c, c->r[A2], 0);
        c->r[A2] += c->fs[0];
        if (!c->r[A1]) {
            native::hit(ignored);
            continue;
        }
        native::hit(created);
        c->r[A7] = native::mov_ld(c, c->r[A2], 1);
        c->r[A2] += c->fs[1];
        c->r[A13] = native::mov(c, cabinet.active);
        return native::call_original(c, cabinet.getprc, kProcessCreated);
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
        {s("switch_unstack"), drain_switches<false>, "switch_unstack"}, {kQueueHasEvent, drain_switches<true>, "switch_unstack: queued"},
        {kProcessCreated, drain_switches<false>, "switch_unstack: continue"},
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
