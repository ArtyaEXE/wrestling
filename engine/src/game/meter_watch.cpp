// LIFEBAR.ASM chooses which wrestler each health meter follows as teammates and opponents change.
#include "game/fighter_motion.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
constexpr uint32_t poll_ticks = 10;
struct {
    uint32_t buddy, rumble, players, opponents, roster, clock, last_change;
    uint32_t sleep_loop, die, normal_tick, rumble_tick, buddy_tick;
} watch;
native::Probe normal("meter watcher: a check"), changed("meter watcher: new opponent"),
    cooldown("meter watcher: within latency"), skipped("meter watcher: no opponent display"),
    empty("meter watcher: empty roster"), rumble_change("meter watcher: rumble toggle"),
    rumble_dead("meter watcher: alternate is dead"), buddy_change("meter watcher: buddy change");

int next_check(gsp_t *c, uint32_t wake)
{
    set_result_flags(c, wake);
    return sleep(c, LoopSleep{watch.sleep_loop}, poll_ticks, wake);
}

uint32_t wrestler(gsp_t *c, uint32_t number)
{
    c->r[A1] = number;
    Frame lookup(c);
    get_process_ptr(c);
    return c->r[A0];
}

bool dead(gsp_t *c, uint32_t number)
{
    c->r[A14] = rd_word(c, wrestler(c, number) + P::PLYRMODE);
    return gsp_sub(c, c->r[A14], P::MODE_DEAD, 0) == 0;
}

int check_opponent(gsp_t *c)
{
    auto &r = c->r;
    native::hit(normal);
    r[A6] = wrestler(c, r[A10]);
    r[A1] = fighter_target(c, r[A6], TargetField::slot);
    if (!gsp_sub(c, r[A1], r[A11], 0)) return next_check(c, watch.normal_tick);
    if (!dead(c, r[A11])) {
        r[A0] = load_field(c, watch.clock, 1);
        r[A1] = gsp_add(c, load_field(c, watch.last_change, 1), eq::display::TSEC / 2, 0);
        gsp_sub(c, r[A0], r[A1], 0);
        if (static_cast<int32_t>(r[A0]) <= static_cast<int32_t>(r[A1])) {
            native::hit(cooldown);
            return next_check(c, watch.normal_tick);
        }
    }
    native::hit(changed);
    r[A7] = wrestler(c, fighter_target(c, r[A6], TargetField::slot));
    r[A0] = fighter_word(c, r[A7], FighterWord::team);
    r[A1] = fighter_word(c, r[A7], FighterWord::roster_slot);
    set_result_flags(c, r[A1]);
    if (!call_cpp<rewire_meter>(c)) return 1;
    r[A14] = load_field(c, watch.clock, 1);
    store_field(c, watch.last_change, 1, r[A14]);
    r[A11] = fighter_target(c, r[A6], TargetField::slot);
    return next_check(c, watch.normal_tick);
}

int toggle_rumble(gsp_t *c)
{
    auto &r = c->r;
    if (dead(c, r[A9] ^ 1u)) {
        native::hit(rumble_dead);
    } else {
        native::hit(rumble_change);
        r[A9] = r[A1];
        set_result_flags(c, r[A9]);
        if (!call_cpp<rewire_meter>(c, {{A0, 1}})) return 1;
        r[A8] = eq::display::TSEC * 4 / poll_ticks;
    }
    return next_check(c, watch.rumble_tick);
}

int check_rumble(gsp_t *c)
{
    if (dead(c, c->r[A9])) return toggle_rumble(c);
    c->r[A8] = gsp_sub(c, c->r[A8], 1, 0);
    return static_cast<int32_t>(c->r[A8]) <= 0 ? toggle_rumble(c) : next_check(c, watch.rumble_tick);
}

int check_buddies(gsp_t *c)
{
    for (unsigned side = 0; side < 2; ++side) {
        const auto drone = side + 2;
        const auto selected = dead(c, side) && !dead(c, drone) ? drone : side;
        auto &displayed = c->r[side ? A9 : A8];
        if (!selected) set_result_flags(c, displayed);
        else gsp_sub(c, displayed, selected, 0);
        if (displayed == selected) continue;
        native::hit(buddy_change);
        displayed = selected;
        set_result_flags(c, selected);
        if (!call_cpp<rewire_meter>(c, {{A0, side}, {A1, selected}})) return 1;
    }
    return next_check(c, watch.buddy_tick);
}

int start_watch(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, watch.buddy);
    if (r[A14]) { r[A8] = 0; r[A9] = 1; return check_buddies(c); }
    r[A14] = rd_word(c, watch.rumble);
    if (r[A14]) { r[A9] = 3; return toggle_rumble(c); }
    auto matches = [&](uint32_t address, unsigned value) {
        r[A14] = rd_word(c, address);
        return !gsp_sub(c, r[A14], value, 0);
    };
    if (matches(watch.players, 3) || matches(watch.opponents, 1)) {
        native::hit(skipped);
        return die(c, watch.die);
    }
    r[A1] = watch.roster;
    for (r[A0] = eq::game::NUM_WRES; r[A0]; --r[A0]) {
        r[A2] = load_wrestler_at_slot(c, r[A1]);
        r[A1] += c->fs[1];
        set_result_flags(c, r[A2]);
        if (!r[A2]) continue;
        r[A10] = fighter_word(c, r[A2], FighterWord::roster_slot);
        r[A11] = fighter_target(c, r[A2], TargetField::slot);
        return check_opponent(c);
    }
    native::hit(empty);
    return die(c, watch.die);
}
}

bool register_meter_watch(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_ptrs(s);
    bind_meter_display(s);
    watch = {s("buddy_mode_on"), s("royal_rumble"), s("PSTATUS"), s("NUM_OPPS"), s("process_ptrs"),
             s("PCNT"), s("__blk276#LAST_REWIRE"), s("PRCLSP"), s("SUCIDE"),
             s("__blk276#loop"), s("__blk276#rloop"), s("__blk276#bloop")};
    const auto start = s("rewire_monitor");
    if (!error.empty()) return false;
    if (!register_native_entry(start, start_watch, "rewire_monitor") ||
        !register_native_entry(watch.normal_tick, check_opponent, "rewire_monitor: nearest opponent") ||
        !register_native_entry(watch.rumble_tick, check_rumble, "rewire_monitor: Royal Rumble") ||
        !register_native_entry(watch.buddy_tick, check_buddies, "rewire_monitor: buddy mode")) {
        error = "cannot register meter monitor";
        return false;
    }
    return true;
}
}
