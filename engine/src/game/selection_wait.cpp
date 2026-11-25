// SELECT.ASM: wait for the last player to finish choosing and for high-score entry to release its screen.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t waiting, active, old_players, exit_now, sleep, exists, cycle; } state;
constexpr uint32_t kWake = 0xff96c7d0u, kFinalWake = 0xff96c930u, kReturned = 0xff96c9f0u;
native::Probe activeWait("select: main wait: a tick"), finalWait("select: main wait: the final 30 ticks"),
              initialsWait("select: are_we_waiting3 / 2: a tick");

int finish(gsp_t *c)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = kReturned;
    return 1;
}
int wait_active(gsp_t *c) { return sleep(c, state.sleep, 1, kWake); }
int wait_final(gsp_t *c) { return sleep(c, state.sleep, 1, kFinalWake); }
int tick_final(gsp_t *c) { return --c->r[A8] ? wait_final(c) : finish(c); }
int check_exit(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, state.exit_now, 0);
    return c->r[A0] ? finish(c) : tick_final(c);
}
int final_wake(gsp_t *c)
{
    native::hit(finalWait);
    c->r[A14] = native::mov_ld(c, state.active, 0);
    return c->r[A14] ? wait_active(c) : check_exit(c);
}
int check_old_players(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, state.old_players, 0);
    if (c->r[A14]) return wait_active(c);
    c->r[A8] = native::mov(c, 30);
    return wait_final(c);
}
int check_active(gsp_t *c)
{
    c->r[A14] = native::mov_ld(c, state.active, 0);
    return c->r[A14] ? wait_active(c) : check_old_players(c);
}
int active_wake(gsp_t *c)
{
    native::hit(activeWait);
    c->r[A14] = native::mov_ld(c, state.waiting, 0);
    if (native::is_p(c)) {
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        wr_word(c, state.waiting, c->r[A14]);
    }
    return check_active(c);
}

template<uint32_t Base>
struct Initials {
    static int query(gsp_t *c, uint32_t continuation) {
        c->r[A0] = gsp_add(c, c->r[A10], eq::game::HI_INPUT_PID, 0);
        c->r[A1] = native::mov(c, 0xffffffff);
        return native::call_original(c, state.exists, Base + continuation);
    }
    static int check(gsp_t *c) { return query(c, 0x80); }
    static int leave(gsp_t *c) { return native::continue_original(c, Base + 0x270); }
    static int wait(gsp_t *c) {
        if (c->z) return leave(c);
        native::hit(initialsWait);
        c->r[A0] = native::mov(c, 1);
        return native::call_original(c, state.sleep, Base + 0xe0);
    }
    static int check_cycle(gsp_t *c) {
        c->r[A0] = eq::game::CYCPID;
        c->r[A1] = native::mov(c, 0xffffffff);
        return native::call_original(c, state.exists, Base + 0x150);
    }
    static int start_cycle(gsp_t *c) {
        if (c->z) return leave(c);
        native::push_regs(c, {A8, A9, A10});
        return native::call_original(c, state.cycle, Base + 0x240);
    }
    static bool install() {
        const std::pair<uint32_t, gsp_native_fn> entries[] = {
            {0, check}, {0x80, wait}, {0xe0, check_cycle},
            {0x150, [](gsp_t *c){ return c->z ? query(c, 0x1e0) : check(c); }},
            {0x1e0, start_cycle},
            {0x240, [](gsp_t *c){ native::pop_regs(c, {A10, A9, A8}); return check(c); }}
        };
        for (const auto &[offset, fn] : entries)
            if (!gsp_native_register(Base + offset, 1, fn, "select: wait for initials")) return false;
        return true;
    }
};
} // namespace

bool register_selection_wait(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    state = {s("are_we_waiting_f"), s("active_flag"), s("OLD_PSTATUS"), s("blow_out"), s("PRCSLP"), s("EXISTP"), s("do_that_cycle")};
    using Before = Initials<0xff96add0u>;
    using After = Initials<0xff970590u>;
    const std::pair<uint32_t, gsp_native_fn> events[] = {
        {s("waitloop"), wait_active}, {kWake, active_wake}, {0xff96c850u, check_active}, {0xff96c890u, check_old_players},
        {s("__blk199#final_waitloop"), wait_final}, {kFinalWake, final_wake}, {0xff96c970u, check_exit},
        {0xff96c9b0u, tick_final}, {0xff96c9c0u, finish}
    };
    if (!error.empty()) return false;
    if (!Before::install() || !After::install()) {
        error = "cannot register select initials wait";
        return false;
    }
    for (const auto &[addr, fn] : events) {
        if (!gsp_native_register(addr, 1, fn, "select: wait for players")) {
            error = "cannot register select wait";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
