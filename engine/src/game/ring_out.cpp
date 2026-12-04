// Ring-outs (SPECIAL.ASM ARE_WE_IN_RING, do_ringout_dufus, kill_when_hit_ground), rewritten in C++.
//
// RING_TIME counts the ticks a wrestler has been inside (positive) or outside (negative). Out over the ropes with
// ring-outs on, it gets hurt when it lands (kill_when_hit_ground). Out four seconds while the other team has been in
// (and ring-outs off): "get back in" (dufus_msg_on). Out seven seconds while every opponent has been in that long (a
// sleeping drone counts as in by how long it has slept): a point of health every eighth tick - and dying of it, with no
// teammate alive, is a disqualification (CREATE_DISQUAL, the round announced). A dead wrestler counts up from 1.
//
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
namespace M = eq::mproc;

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

struct Regs {
    uint32_t &a0, &a1, &a2, &a3, &a4, &a7, &a9, &a10, &a14;
    explicit Regs(gsp_t *c)
        : a0(c->r[A0]), a1(c->r[A1]), a2(c->r[A2]), a3(c->r[A3]), a4(c->r[A4]), a7(c->r[A7]), a9(c->r[A9]),
          a10(c->r[A10]), a14(c->r[A14])
    {
    }
};

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// Visit the opponents in roster order. The scratch outputs preserve the legacy caller's loop state.
template <typename F>
bool each_opponent(gsp_t *c, Regs &r, uint32_t side, F stop)
{
    r.a1 = G::NUM_WRES;
    r.a2 = A.process_ptrs;
    for (; r.a1 != 0; r.a1--) {
        r.a3 = rd_long(c, r.a2);
        r.a2 += 32;
        if (!r.a3) continue;
        if ((r.a14 = rd_word(c, r.a3 + P::PLYR_SIDE)) == side) continue;
        if (stop(r.a3)) return true;
    }
    return false;
}

// Out four seconds, the other team in: "get back in" (not with ring-outs on). A0: RING_TIME.
bool ringout_dufus(gsp_t *c, Regs &r, uint32_t fighter, uint32_t time, bool direct)
{
    if ((r.a14 = rd_word(c, A.ring_out_on)) != 0) return true;
    if (s32(time) >= -s32(kDufusTime)) return true;
    const uint32_t kept[] = {r.a0, r.a1, r.a2, r.a3, r.a7, r.a9, r.a10};
    const auto side = r.a0 = rd_word(c, fighter + P::PLYR_SIDE);
    const bool spared = each_opponent(c, r, side, [&](uint32_t other) {
        return s32(r.a14 = rd_word(c, other + P::RING_TIME)) <= s32(kDufusTime);
    });
    bool ok = true;
    if (!spared) {
        hit(p_dufus);
        constexpr uint32_t message = 3, id = 0x4000 | G::AWARD_PID;
        const ProcessLocals args{c->r[A8], message, fighter, c->r[A11]};
        if (direct && spawn_process(c, fighter, id, A.dufus_msg_on, args)) {
            hit(p_direct_spawn);
        } else {
            // Allocation diagnostics observe the nested call and its seven saved registers.
            const Frame frame(c);
            c->r[SP] -= 7 * 32;
            r.a9 = message;
            r.a10 = fighter;
            ok = create(c, id, A.dufus_msg_on);
            c->r[SP] += 7 * 32;
        }
    }
    r.a0 = kept[0], r.a1 = kept[1], r.a2 = kept[2], r.a3 = kept[3], r.a7 = kept[4], r.a9 = kept[5], r.a10 = kept[6];
    return ok;
}

// Out too long: a point of health; dead of it with no teammate alive (or a zombie): disqualified.
bool out_too_long(gsp_t *c, Regs &r, uint32_t fighter, bool direct)
{
    hit(p_hurt);
    const auto dead = apply_environment_damage(c, rd_word(c, fighter + P::PLYRNUM), -1);
    if (!dead) return false;
    if (!*dead) return true;
    hit(p_died);
    if (rd_word(c, fighter + P::PLYRMODE) != P::MODE_DEAD)
        wr_word(c, fighter + P::PLYRMODE, P::MODE_DEAD);
    const auto side = r.a0 = rd_word(c, fighter + P::PLYR_SIDE);
    r.a1 = G::NUM_WRES;
    r.a2 = A.process_ptrs;
    for (; r.a1 != 0; r.a1--) {
        r.a3 = rd_long(c, r.a2);
        r.a2 += 32;
        if (!r.a3 || r.a3 == fighter) continue;
        if ((r.a14 = rd_word(c, r.a3 + P::PLYR_SIDE)) != side) continue;
        if ((r.a14 = rd_word(c, r.a3 + P::PLYRMODE)) != P::MODE_DEAD) return true;  // a teammate alive
        if (((r.a14 = rd_word(c, r.a3 + P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) return true;
    }
    hit(p_disqual);
    if (direct && can_spawn_processes(c, A.create_disqual, 2) && can_spawn_processes(c, A.announce_rnd_winner, 2)) {
        const ProcessLocals args{c->r[A8], r.a9, r.a10, c->r[A11]};
        hit(p_direct_spawn);
        return spawn_process(c, fighter, G::CYCPID, A.create_disqual, args) &&
               spawn_process(c, fighter, G::ANNC_PID, A.announce_rnd_winner, args);
    }
    return create(c, G::CYCPID, A.create_disqual) && create(c, G::ANNC_PID, A.announce_rnd_winner);
}

}  // namespace

void update_ring_out(gsp_t *c, uint32_t fighter)
{
    Regs r(c);
    if ((r.a14 = rd_word(c, A.halt)) != 0) return;
    hit(p_tick);
    if ((r.a14 = rd_word(c, fighter + P::PLYRMODE)) == P::MODE_DEAD) {
        hit(p_dead);
        const auto previous = rd_word(c, fighter + P::RING_TIME);
        r.a0 = s32(previous) <= 0 ? 1 : previous + 1;
        wr_word(c, fighter + P::RING_TIME, r.a0);
        return;
    }
    // all opponents down (the closest is a dead one only then): nothing
    const auto closest = rd_long(c, A.process_ptrs + 32 * rd_word(c, fighter + P::CLOSEST_NUM));
    if ((r.a14 = rd_word(c, closest + P::PLYRMODE)) == P::MODE_DEAD) return;
    const bool direct = c->running_slice == GSP_DIRECT_TASK;
    auto time = rd_word(c, fighter + P::RING_TIME);
    const auto outside = r.a14 = rd_word(c, fighter + P::INRING);
    if (s32(time) >= 0) {
        ++time;
        if (outside) {
            hit(p_left);
            time = static_cast<uint32_t>(-1);
            if ((r.a14 = rd_word(c, A.ring_out_on)) != 0) {
                hit(p_killer);
                r.a9 = fighter;
                const ProcessLocals args{c->r[A8], fighter, r.a10, c->r[A11]};
                const auto child = direct ? spawn_process(c, fighter, 0, A.kill_when_hit_ground, args) : std::nullopt;
                // CREATE0 leaves the allocated slot in A0. The original writes that value to RING_TIME.
                if (child) {
                    hit(p_direct_spawn);
                    time = *child;
                } else {
                    r.a0 = time;
                    if (!create(c, 0, A.kill_when_hit_ground)) return;
                    time = r.a0;
                }
            }
        }
    } else {
        --time;
        if (!outside) {
            hit(p_back);
            time = 1;
        }
    }
    wr_word(c, fighter + P::RING_TIME, r.a0 = time);
    if (!ringout_dufus(c, r, fighter, time, direct)) return;
    if (s32(time) >= -s32(kOutTime)) return;
    if ((r.a14 = rd_word(c, A.pcnt) << 29) != 0) return;  // every eighth tick
    hit(p_long);
    const auto side = r.a0 = rd_word(c, fighter + P::PLYR_SIDE);
    const bool spared = each_opponent(c, r, side, [&](uint32_t other) {
        r.a14 = rd_word(c, other + P::RING_TIME);
        if ((r.a4 = rd_word(c, other + M::PTIME)) != 1) {  // a sleeping drone: as if in for its sleep
            r.a4 = 0x7FFF - r.a4;
            r.a14 += r.a4;
        }
        return s32(r.a14) <= s32(kOutTime);
    });
    if (!spared) out_too_long(c, r, fighter, direct);
}

namespace {

// The process: thrown out over the ropes (A9: the wrestler), it takes 150 when it touches the ground.
int killer(gsp_t *c)
{
    const bool direct = c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c);
    auto args = direct ? load_process_locals(c, c->r[A13])
                       : ProcessLocals{c->r[A8], c->r[A9], c->r[A10], c->r[A11]};
    if (direct) hit(p_direct_landing);
    const auto fighter = args.a9;
    const auto ground = args.a10 = rd_word(c, fighter + P::GROUND_Y);
    const auto height = args.a11 = rd_word(c, fighter + P::OBJ_YPOSINT);
    publish_process_locals(c, args);
    if (ground != height) return sleep(c, A.prcslp, 1, A.killer_wake);
    hit(p_landed);
    if (!apply_environment_damage(c, rd_word(c, fighter + P::PLYRNUM), -150)) return 1;
    return die(c, A.sucide);
}

int entry(gsp_t *c)
{
    update_ring_out(c, c->r[A13]);
    return c->stop ? 1 : returns(c);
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
