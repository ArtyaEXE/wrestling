// WRESTLE.ASM, from the first match tick through the game process's RETP.
#include "game/match_flow.h"
#include "game/background.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/wrestler_sprites.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;

struct {
    uint32_t tick, sleep, next_tick, timeout_wake, winner_wake, announcer_wake, after_return;
    uint32_t bg_count, audit_display, match_over, round_tick, time, players, halt, timers, rounds[2];
    uint32_t audits, cheer, timeout_message, winner;
} match;

using native::hit;
native::Probe ticking("game loop: tick"), background("game loop: BGND_UD1"), audit_delay("game loop: audit delay"),
    finished("game loop: match over"), playing("game loop: clock running"), attract("game loop: attract rollover"),
    timeout("game loop: timeout"), before_winner("game loop: timeout shadows"), after_winner("game loop: winner shadows"),
    waiting("game loop: announcer busy"), deciding("game loop: check rounds"), won("game loop: two rounds won");

int tick(gsp_t *c)
{
    hit(ticking);
    if (!call_cpp<check_collisions>(c) || !call_cpp<confine_attached_wrestlers>(c) ||
        !call_cpp<layout_wrestler_sprites>(c)) return 1;

    auto remaining = rd_word(c, match.bg_count);
    set_result_flags(c, remaining);
    if (--remaining == 0) {
        c->r[A2] = gsp_add(c, remaining, 1, 0);
        c->r[A14] = rd_word(c, match.audit_display); // TODO(6.3): cut, cabinet audit overlay
        set_result_flags(c, c->r[A14]);
        if (c->r[A14]) {
            hit(audit_delay);
            remaining = 1;
        } else {
            hit(background);
            if (!call_cpp<update_main_background>(c)) return 1;
            remaining = 8;
        }
    }
    c->r[A2] = remaining;
    wr_word(c, match.bg_count, remaining);
    return sleep(c, match.sleep, 1, match.next_tick);
}

int start_timeout(gsp_t *c)
{
    hit(timeout);
    wr_word(c, match.halt, 1);
    for (unsigned side = 0; side < 2; ++side) {
        c->r[A1] = side;
        get_process_ptr(c);
        const auto wrestler = c->r[A0];
        for (const auto axis : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL}) wr_long(c, wrestler + axis, 0);
        wr_long(c, match.timers + side * 32, ~0u);
    }
    c->r[A1] = ~0u;
    set_result_flags(c, c->r[A1]);
    if (!call(c, match.cheer) || !create(c, G::CYCPID, match.timeout_message)) return 1;
    c->r[A9] = 55; // Process local: refresh shadows each tick before announcing the winner.
    set_result_flags(c, c->r[A9]);
    return sleep(c, match.sleep, 1, match.timeout_wake);
}

int after_tick(gsp_t *c)
{
    read_switches(c);
    c->r[A0] = rd_word(c, match.match_over);
    set_result_flags(c, c->r[A0]);
    if (c->r[A0]) {
        hit(finished);
        if (!call(c, match.audits)) return 1; // TODO(6.3): cut, cabinet postgame accounting
        c->pc = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
        c->r[A7] = match.after_return;
        return resume_game_flow(c);
    }
    for (;;) {
        scroll_world(c);
        const auto count = gsp_add(c, rd_word(c, match.round_tick), 1, 0);
        wr_word(c, match.round_tick, count);
        c->r[A0] = rd_long(c, match.time);
        set_result_flags(c, c->r[A0]);
        if (c->r[A0]) {
            hit(playing);
            return tick(c);
        }
        c->r[A14] = rd_word(c, match.players);
        if (c->r[A14]) return start_timeout(c);
        hit(attract);
        c->r[A14] = 0x00090009; // Tens and units of the demonstration clock.
        wr_long(c, match.time, c->r[A14]);
        // The original scrolls and advances the round counter once more before the next collision pass.
    }
}

bool refresh_shadows(gsp_t *c)
{
    save_register(c, c->r[A9]);
    save_register(c, c->r[A11]);
    if (!call_cpp<layout_wrestler_sprites>(c)) return false;
    c->r[A11] = restore_register(c);
    c->r[A9] = restore_register(c);
    return true;
}

int timeout_shadows(gsp_t *c)
{
    hit(before_winner);
    if (!refresh_shadows(c)) return 1;
    if (--c->r[A9]) return sleep(c, match.sleep, 1, match.timeout_wake);
    if (!create(c, G::ANNC_PID, match.winner)) return 1;
    c->r[A9] = 28;
    return sleep(c, match.sleep, 1, match.winner_wake);
}

int winner_shadows(gsp_t *c)
{
    hit(after_winner);
    if (!refresh_shadows(c)) return 1;
    if (--c->r[A9]) return sleep(c, match.sleep, 1, match.winner_wake);
    delete_objects_by_id(c, G::CLSNEUT | G::TYPTEXT | G::SUBMES1);
    return sleep(c, match.sleep, 1, match.announcer_wake);
}

int wait_for_announcer(gsp_t *c)
{
    if (!call_cpp<layout_wrestler_sprites>(c)) return 1;
    if (find_other_process(c, G::ANNC_PID, ~0u)) {
        hit(waiting);
        return sleep(c, match.sleep, 1, match.announcer_wake);
    }
    hit(deciding);
    for (auto rounds : match.rounds) {
        c->r[A0] = rd_word(c, rounds);
        if (!gsp_sub(c, c->r[A0], 2, 0)) {
            hit(won);
            wr_word(c, match.match_over, 2);
            break;
        }
    }
    return tick(c);
}
} // namespace

int first_match_tick(gsp_t *c) { return tick(c); }

bool register_game_loop(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    match = {s("__blk363#loop"), s("PRCSLP"), s("WRESTLE::__blk363.no_bg.wake"), s("WRESTLE::__blk363.wait.wake"),
             s("WRESTLE::__blk363.wait1.wake"), s("WRESTLE::__blk363.wait2.wake"), s("__blk363#not_over"),
             s("bgnd_cntr"), s("audit_ud_flag"), s("match_over"), s("round_tickcount"), s("match_time"), s("PSTATUS"),
             s("HALT"), s("MATCH_TIMERS"), {s("p1rounds"), s("p2rounds")}, s("postgame_audits"), s("DO_CROWD_CHEER"),
             s("CREATE_TIMEOUT"), s("announce_rnd_winner")};
    if (!error.empty()) return false;
    const std::pair<uint32_t, gsp_native_fn> entries[] = {{match.tick, tick}, {match.next_tick, after_tick},
        {match.timeout_wake, timeout_shadows}, {match.winner_wake, winner_shadows}, {match.announcer_wake, wait_for_announcer}};
    for (auto [address, fn] : entries) {
        if (!gsp_native_register_entry(address, fn, "match loop (C++)")) {
            error = "cannot register match loop entry";
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
