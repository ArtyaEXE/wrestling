// Ring-outs (SPECIAL.ASM ARE_WE_IN_RING, do_ringout_dufus, kill_when_hit_ground), rewritten in C++.
//
// RING_TIME counts the ticks a wrestler has been inside (positive) or outside (negative). Out over the ropes with
// ring-outs on, it gets hurt when it lands (kill_when_hit_ground). Out four seconds while the other team has been in
// (and ring-outs off): "get back in" (dufus_msg_on). Out seven seconds while every opponent has been in that long (a
// sleeping drone counts as in by how long it has slept): a point of health every eighth tick - and dying of it, with no
// teammate alive, is a disqualification (CREATE_DISQUAL, the round announced). A dead wrestler counts up from 1.
//
#include "game/fighter_motion.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include <string>
#include <tuple>

#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace D = eq::display;

constexpr uint32_t kOutTime = 7 * D::TSEC;            // #out_time
constexpr uint32_t kDufusTime = kOutTime - 3 * D::TSEC;  // four seconds

struct Addr {
    uint32_t halt, process_ptrs, ring_out_on, pcnt;
    uint32_t kill_when_hit_ground, dufus_msg_on, create_disqual, announce_rnd_winner, prcslp, sucide;
    uint32_t entry, killer_wake;
} A;

using native::Probe;
using native::hit;
Probe p_tick("ring-out (C++): a tick"), p_dead("ring-out (C++): dead: counts up"),
    p_left("ring-out (C++): left the ring"), p_killer("ring-out (C++): left the ring: hurt on landing"),
    p_back("ring-out (C++): back in"), p_long("ring-out (C++): out too long: the others checked"),
    p_hurt("ring-out (C++): out too long: hurt"), p_died("ring-out (C++): died of it"),
    p_disqual("ring-out (C++): died of it: disqualified"), p_dufus("ring-out (C++): get back in, dummy"),
    p_landed("ring-out (C++): thrown out: landed, hurt"),
    p_direct_spawn("ring-out: spawned from task data"), p_direct_landing("ring-out: resumed landing from task data");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

template <class Predicate>
bool any_wrestler(gsp_t *c, Predicate matches)
{
    for (unsigned index = 0; index < G::NUM_WRES; ++index) {
        const auto wrestler = wrestler_at_slot(c, A.process_ptrs + 32 * index);
        if (wrestler && matches(wrestler)) return true;
    }
    return false;
}

bool opponents_inside(gsp_t *c, uint32_t fighter, uint32_t ticks, bool include_sleep)
{
    const auto side = fighter_word(c, fighter, FighterWord::team);
    return !any_wrestler(c, [=](uint32_t other) {
        if (fighter_word(c, other, FighterWord::team) == side) return false;
        auto time_inside = rd_word(c, other + P::RING_TIME);
        if (include_sleep) {
            const auto period = process_ticks(c, other);
            if (period != 1) time_inside += 0x7FFF - period;
        }
        return s32(time_inside) <= s32(ticks);
    });
}

std::optional<uint32_t> launch_ring_task(gsp_t *c, uint32_t fighter, uint32_t id, uint32_t wake,
                                         const ProcessLocals &args, unsigned saved_slots = 0)
{
    if (const auto child = spawn_process(c, fighter, id, wake, args)) {
        hit(p_direct_spawn);
        return child;
    }
    return create_child_with_diagnostics(c, fighter, id, wake, args, saved_slots);
}

bool ringout_dufus(gsp_t *c, uint32_t fighter, uint32_t time)
{
    if (rd_word(c, A.ring_out_on) || s32(time) >= -s32(kDufusTime) ||
        !opponents_inside(c, fighter, kDufusTime, false)) return true;

    hit(p_dufus);
    constexpr uint32_t message = 3, id = 0x4000 | G::AWARD_PID;
    const auto caller = current_process_locals(c);
    // One subroutine call and the seven saved registers precede diagnostic allocation.
    return launch_ring_task(c, fighter, id, A.dufus_msg_on, {caller.a8, message, fighter, caller.a11}, 8).has_value();
}

// Out too long: a point of health; dead of it with no teammate alive (or a zombie): disqualified.
bool out_too_long(gsp_t *c, uint32_t fighter)
{
    hit(p_hurt);
    const auto dead = apply_environment_damage(c, fighter_word(c, fighter, FighterWord::roster_slot), -1);
    if (!dead) return false;
    if (!*dead) return true;
    hit(p_died);
    if (fighter_word(c, fighter, FighterWord::mode) != P::MODE_DEAD)
        set_fighter_word(c, fighter, FighterWord::mode, P::MODE_DEAD);
    const auto side = fighter_word(c, fighter, FighterWord::team);
    const bool has_teammate = any_wrestler(c, [=](uint32_t other) {
        return other != fighter && fighter_word(c, other, FighterWord::team) == side &&
               (fighter_word(c, other, FighterWord::mode) != P::MODE_DEAD ||
                (rd_word(c, other + P::STATUS_FLAGS) & P::M_ZOMBIE));
    });
    if (has_teammate) return true;
    hit(p_disqual);
    const auto args = current_process_locals(c);
    return launch_ring_task(c, fighter, G::CYCPID, A.create_disqual, args) &&
           launch_ring_task(c, fighter, G::ANNC_PID, A.announce_rnd_winner, args);
}

}  // namespace

bool update_ring_out(gsp_t *c, uint32_t fighter)
{
    if (rd_word(c, A.halt)) return true;
    hit(p_tick);
    if (fighter_word(c, fighter, FighterWord::mode) == P::MODE_DEAD) {
        hit(p_dead);
        const auto previous = rd_word(c, fighter + P::RING_TIME);
        wr_word(c, fighter + P::RING_TIME, s32(previous) <= 0 ? 1 : previous + 1);
        return true;
    }
    // all opponents down (the closest is a dead one only then): nothing
    const auto closest = wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, fighter, TargetField::slot));
    if (fighter_word(c, closest, FighterWord::mode) == P::MODE_DEAD) return true;
    auto time = rd_word(c, fighter + P::RING_TIME);
    const auto outside = fighter_word(c, fighter, FighterWord::ring_level);
    if (s32(time) >= 0) {
        ++time;
        if (outside) {
            hit(p_left);
            time = static_cast<uint32_t>(-1);
            if (rd_word(c, A.ring_out_on)) {
                hit(p_killer);
                auto args = current_process_locals(c);
                args.a9 = fighter;
                publish_process_locals(c, args);
                const auto child = launch_ring_task(c, fighter, 0, A.kill_when_hit_ground, args);
                // CREATE0 leaves the allocated slot in A0. The original writes that value to RING_TIME.
                if (!child) return false;
                time = *child;
            }
        }
    } else {
        --time;
        if (!outside) {
            hit(p_back);
            time = 1;
        }
    }
    wr_word(c, fighter + P::RING_TIME, time);
    if (!ringout_dufus(c, fighter, time)) return false;
    if (s32(time) >= -s32(kOutTime)) return true;
    if (rd_word(c, A.pcnt) & 7u) return true;  // every eighth tick
    hit(p_long);
    return !opponents_inside(c, fighter, kOutTime, true) || out_too_long(c, fighter);
}

namespace {

// The process: thrown out over the ropes (A9: the wrestler), it takes 150 when it touches the ground.
int killer(gsp_t *c)
{
    auto [args, scheduled] = resume_process_locals(c);
    if (scheduled) hit(p_direct_landing);
    const auto fighter = args.a9;
    const auto ground = args.a10 = fighter_word(c, fighter, FighterWord::ground_height);
    const auto height = args.a11 = rd_word(c, fighter + P::OBJ_YPOSINT);
    publish_process_locals(c, args);
    if (ground != height) return sleep(c, A.prcslp, 1, A.killer_wake);
    hit(p_landed);
    if (!apply_environment_damage(c, fighter_word(c, fighter, FighterWord::roster_slot), -150)) return 1;
    return die(c, A.sucide);
}

int entry(gsp_t *c)
{
    return update_ring_out(c, Process(c).base) ? returns(c) : 1;
}

}  // namespace

bool register_ring_out(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_health_adjustment(s);
    bind_process_lists(s);
    A = {s("HALT"), s("process_ptrs"), s("ring_out_on"), s("PCNT"),
         s("kill_when_hit_ground"), s("dufus_msg_on"), s("CREATE_DISQUAL"),
         s("announce_rnd_winner"), s("PRCSLP"), s("SUCIDE"),
         s("ARE_WE_IN_RING"), 0};
    // kill_when_hit_ground wakes after its SLEEPK 1, just before the JRUC back (16 bits) to #kill_him
    A.killer_wake = s("__blk1141#kill_him") - 0x10;
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : {std::tuple{A.entry, &entry, "ARE_WE_IN_RING (C++)"},
                                         std::tuple{A.kill_when_hit_ground, &killer, "kill_when_hit_ground (C++)"},
                                         std::tuple{A.killer_wake, &killer, "kill_when_hit_ground (C++): wake"}})
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}

}  // namespace wwf::game
