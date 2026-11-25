// PROGRESS.ASM: camera flash processes during matches and on the prematch screens.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t flag, reduce, top, status, opponents, series, flash, getprc, percent, sleep, die;
} arena;
constexpr uint32_t kNormalStarted = 0xff9b0380u, kHighStarted = 0xff9b0510u, kAfterChance = 0xff9b0660u,
                   kAfterFlash = 0xff9b0760u, kWake = 0xff9b07b0u;
native::Probe normal("START_FLASHES: normal"), high("START_HI_FLASHES: high"),
    skip("SET_GAME_FLASHES: gated"), tick("SET_GAME_FLASHES2: a tick"), spawned("SET_GAME_FLASHES2: a flash");

template<bool High>
int request_flashes(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, arena.flag, 0);
    if (c->r[A0]) return returns(c);
    c->r[A14] = native::mov_ld(c, arena.reduce, 0);
    if (c->r[A14]) return returns(c);
    if constexpr (!High) {
        c->r[A0] = gsp_ld(c, arena.top, 1);
        gsp_sub(c, c->r[A0], 0x19c000u, 0);
        if (native::is_gt(c)) return returns(c);
    }
    native::hit(High ? high : normal);
    c->r[A8] = High ? 40 : 18;
    c->r[A9] = High ? 1000 : 500;
    c->r[A1] = eq::game::FLASH_PID;
    c->r[A7] = native::mov(c, arena.series);
    return native::call_original(c, arena.getprc, High ? kHighStarted : kNormalStarted);
}

int mark_started(gsp_t *c)
{
    c->r[A0] = 1;
    gsp_st(c, arena.flag, 0, 1);
    return returns(c);
}

int end_series(gsp_t *c)
{
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, arena.flag, 0, 0);
    return die(c, arena.die);
}

int check_match(gsp_t *c)
{
    c->r[A0] = rd_word(c, arena.status);
    if (gsp_sub(c, c->r[A0], 3, 0)) {
        c->r[A0] = rd_word(c, arena.opponents);
        gsp_sub(c, c->r[A0], 2, 0);
        if (native::is_ge(c)) {
            native::hit(skip);
            return end_series(c);
        }
    }
    c->r[A0] = native::mov(c, c->r[A9]);
    return native::call_original(c, arena.percent, kAfterChance);
}

int wait_flash(gsp_t *c)
{
    c->r[A0] = native::mov(c, 2);
    return sleep(c, arena.sleep, c->r[A0], kWake);
}

int flash_tick(gsp_t *c)
{
    native::hit(tick);
    if (gsp_sub(c, c->r[A9], 1000, 0)) {
        const auto sample = native::in_word(c, native::kInHcount, 0xc00001c0u);
        c->r[A0] = gsp_srl(c, sample, 1);
        if (!c->c) return wait_flash(c);
    }
    native::hit(spawned);
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, arena.flash);
    return native::call_original(c, arena.getprc, kAfterFlash);
}

int chance_checked(gsp_t *c)
{
    return c->c || c->z ? end_series(c) : flash_tick(c);
}

int wake_flash(gsp_t *c)
{
    return --c->r[A8] ? flash_tick(c) : end_series(c);
}
} // namespace

bool register_arena_flashes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    arena = {s("FLASH_FLAG"), s("reduce_bog"), s("WORLDTLY"), s("PSTATUS"), s("NUM_OPPS"), s("SET_GAME_FLASHES"),
             s("RANDOM_GAME_FLASHES"), s("GETPRC"), s("RNDPER"), s("PRCSLP"), s("SUCIDE")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("START_FLASHES"), request_flashes<false>, "START_FLASHES"}, {s("START_HI_FLASHES"), request_flashes<true>, "START_HI_FLASHES"},
        {kNormalStarted, mark_started, "START_FLASHES: started"}, {kHighStarted, mark_started, "START_HI_FLASHES: started"},
        {arena.series, check_match, "SET_GAME_FLASHES"}, {kAfterChance, chance_checked, "SET_GAME_FLASHES: chance checked"},
        {s("SET_GAME_FLASHES2"), flash_tick, "SET_GAME_FLASHES2"}, {kAfterFlash, wait_flash, "NO_CREATE_RANDOM_G"},
        {kWake, wake_flash, "SET_GAME_FLASHES2: wake"}, {s("NO_CREATE_ANY_FLASH"), end_series, "NO_CREATE_ANY_FLASH"}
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
