// The drone's movement and difficulty helpers: the explicit C++ functions against the original's
// routines at their addresses. Covers the sine_t table over every direction and distances 0-9 (dirs
// 12-15 of distance 4 read the words after the table, and a hang-back distance with the team
// ranking, 5 and more, reads all of the place there), the place search around the ring, the skill
// for the round and the stack addresses the draws mix in.
#include "game/drone_motion.h"
#include "game/cmos.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>
#include <vector>

namespace wwf::game { bool register_drone_ai(const SymbolLookup &, std::string &); }

namespace {

using namespace wwf;
using namespace game;
namespace P = eq::plyr;
namespace G = eq::game;
namespace Dm = eq::damage;
namespace R = eq::ring;

struct Case {
    uint32_t me_x = R::RING_X_CENTER, me_z = R::RING_Z_CENTER;
    uint32_t opp_x = R::RING_X_CENTER, opp_z = R::RING_Z_CENTER;
    uint32_t target_x = 0, target_z = 0;
    uint32_t direction = 0, distance = 0, behavior = 0;
    uint32_t old_stick = 0, range = 0;
    uint32_t control = P::PTYPE_DRONE, skill = 8, variation = 0;
    uint32_t round = 1, winstreak = 0, rounds = 0, pstatus = 1, ladder = 0, difficulty = 6;
    uint32_t seed = 0x12345678u, hcount = 1;
};

void prepare(machine::Machine &m, const Case &k)
{
    auto &c = m.cpu;
    const auto me = m.symbol("SPRCSTR"), opponent = me + eq::mproc::SPRCSIZ;
    std::fill_n(m.ram.begin() + (me - machine::kRamBase) / 8, 2 * eq::mproc::SPRCSIZ / 8, 0);
    gsp_set_st(&c, 0x30);
    for (unsigned i = 0; i < 32; ++i) c.r[i] = i + 32;
    c.r[A7] = k.old_stick;  // the drone's controls before the tick (the drift restores them)
    c.r[A9] = kGspBack;
    c.r[A13] = me;
    c.r[A8] = opponent;
    c.r[SP] = eq::sys::STCKST;
    wr_word(&c, me + P::OBJ_XPOSINT, k.me_x);
    wr_word(&c, me + P::OBJ_ZPOSINT, k.me_z);
    wr_word(&c, opponent + P::OBJ_XPOSINT, k.opp_x);
    wr_word(&c, opponent + P::OBJ_ZPOSINT, k.opp_z);
    wr_word(&c, me + P::DRN_SEEKDIR, k.direction);
    wr_word(&c, me + P::DRN_SEEKDIST, k.distance);
    wr_word(&c, me + P::DRN_MODE, k.behavior);
    wr_word(&c, me + P::DRN_JOY, k.old_stick);
    wr_word(&c, me + P::DRN_SKILL, k.skill);
    wr_word(&c, me + P::DRN_SKILLRNDM, k.variation);
    wr_word(&c, me + P::PLYR_TYPE, k.control);
    wr_word(&c, m.symbol("PSTATUS"), k.pstatus);
    wr_word(&c, m.symbol("current_round"), k.round);
    wr_word(&c, m.symbol("p1winstreakd"), k.winstreak);
    wr_word(&c, m.symbol("p1winstreakd") + 16, k.winstreak);
    wr_word(&c, m.symbol("p1rounds"), k.rounds);
    wr_word(&c, m.symbol("p1rounds") + 16, k.rounds);
    wr_long(&c, m.symbol("CURRENT_LADDER"), m.symbol("LADDER") + k.ladder * 32);
    write_cmos_value(&c, eq::link::ADJUSTORG + eq::audit::ADJDIFF * eq::link::ADJ_SIZE, k.difficulty,
                     CmosSize::long_word);
    for (uint32_t i = 0; i < Dm::AT_NUM * G::NUM_WRES; ++i) wr_word(&c, m.symbol("atkcnt_t") + 16 * i, 0xAAAA);
    wr_long(&c, m.symbol("RAND"), k.seed);
    m.hcount_seed = k.hcount;
}

struct Pair {
    machine::Machine original, native;
    std::string error;

    bool init()
    {
        return original.init("../../xlat", error) && native.init("../../xlat", error);
    }

    // The original machine runs the translated routine: nothing registered, the routine pushed as the
    // original callers do (or entered as a code target). `a2` is the routine's A2 (a range or a direction).
    bool run_original(const Case &k, const char *routine, bool pushed, uint32_t a2)
    {
        gsp_native_clear();
        game_ram_bytes = original.ram.data();
        prepare(original, k);
        auto &c = original.cpu;
        c.r[A0] = k.target_x;
        c.r[A1] = k.target_z;
        c.r[A2] = a2;
        c.r[A3] = k.distance * 20;
        const auto address = original.symbol(routine);
        return pushed ? gsp_call(&c, address) != 0 : gsp_run_until(&c, address, kGspBack) != 0;
    }

    // The native side: the same state, then the explicit function. `pushed` adds the return word the
    // original's CALL left (its stack address is what a draw mixes in).
    bool prepare_native(const Case &k)
    {
        gsp_native_clear();
        game_ram_bytes = native.ram.data();
        prepare(native, k);
        return register_drone_ai([&](const char *name) { return native.symbol(name); }, error);
    }

    uint32_t me() const { return native.symbol("SPRCSTR"); }
    uint32_t opponent() const { return native.symbol("SPRCSTR") + eq::mproc::SPRCSIZ; }
};

uint32_t joy(machine::Machine &m)
{
    return rd_word(&m.cpu, m.symbol("SPRCSTR") + P::DRN_JOY);
}

uint32_t state_word(machine::Machine &m, uint32_t field)
{
    return rd_word(&m.cpu, m.symbol("SPRCSTR") + field);
}

// drone_seekxz: the stick toward a place, its flags and the controls it leaves.
bool check_seek_stick(Pair &p, const Case &k)
{
    if (!p.run_original(k, "drone_seekxz", true, k.range)) return false;
    const auto want = p.original.cpu.r[A0];
    const auto want_joy = joy(p.original);
    const bool want_z = p.original.cpu.z;
    if (!p.prepare_native(k)) return false;
    const auto got = seek_stick(&p.native.cpu, p.me(), k.target_x, k.target_z, k.range);
    if (got != want || joy(p.native) != want_joy || (got == 0) != want_z) {
        std::fprintf(stderr, "drone_seekxz: target %u/%u range %u: %08x %08x, joy %04x %04x\n", k.target_x, k.target_z,
                     k.range, got, want, joy(p.native), want_joy);
        return false;
    }
    return true;
}

// drone_seek / drone_seek2: toward the opponent.
bool check_seek_opponent(Pair &p, const Case &k, bool short_seek)
{
    if (!p.run_original(k, short_seek ? "drone_seek" : "drone_seek2", true, k.range)) return false;
    const auto want = p.original.cpu.r[A0];
    const auto want_joy = joy(p.original);
    if (!p.prepare_native(k)) return false;
    const auto got = seek_opponent(&p.native.cpu, p.me(), p.opponent(), short_seek ? 70 : k.range);
    if (got != want || joy(p.native) != want_joy) {
        std::fprintf(stderr, "%s: range %u: %08x %08x, joy %04x %04x\n", short_seek ? "drone_seek" : "drone_seek2",
                     short_seek ? 70 : k.range, got, want, joy(p.native), want_joy);
        return false;
    }
    return true;
}

// __blk554#drn_getxz: the place, the words after the table included.
bool check_place(Pair &p, const Case &k)
{
    if (!p.run_original(k, "__blk554#drn_getxz", true, k.direction)) return false;
    const auto want_x = p.original.cpu.r[A0];
    const auto want_z = p.original.cpu.r[A1];
    const bool want_ok = p.original.cpu.r[A2] != 0;
    if (!p.prepare_native(k)) return false;
    const auto got = drone_place_at(&p.native.cpu, p.opponent(), k.direction, k.distance);
    if (got.ok != want_ok || (want_ok && (got.x != want_x || got.z != want_z))) {
        std::fprintf(stderr, "drn_getxz: dir %u distance %u from %u/%u: %d %08x/%08x, want %d %08x/%08x\n", k.direction,
                     k.distance, k.opp_x, k.opp_z, got.ok, got.x, got.z, want_ok, want_x, want_z);
        return false;
    }
    return true;
}

// drone_seekdirdist: the place search, the stick and the drift - its draw's stack address included.
bool check_seek_direction_distance(Pair &p, const Case &k)
{
    if (!p.run_original(k, "drone_seekdirdist", true, k.range)) return false;
    const auto want_direction = state_word(p.original, P::DRN_SEEKDIR);
    const auto want_distance = state_word(p.original, P::DRN_SEEKDIST);
    const auto want_joy = joy(p.original);
    const auto want_behavior = state_word(p.original, P::DRN_MODE);
    const auto want_random = rd_long(&p.original.cpu, p.original.symbol("RAND"));
    if (!p.prepare_native(k)) return false;
    gsp_push(&p.native.cpu, kGspBack);
    const bool ok = seek_direction_distance(&p.native.cpu, p.me(), p.opponent(), k.old_stick, 0);
    if (!ok || state_word(p.native, P::DRN_SEEKDIR) != want_direction ||
        state_word(p.native, P::DRN_SEEKDIST) != want_distance || joy(p.native) != want_joy ||
        state_word(p.native, P::DRN_MODE) != want_behavior ||
        rd_long(&p.native.cpu, p.native.symbol("RAND")) != want_random) {
        std::fprintf(stderr, "drone_seekdirdist: dir %u distance %u behavior %u from %u/%u: dir %u/%u, joy %04x/%04x\n",
                     k.direction, k.distance, k.behavior, k.opp_x, k.opp_z, state_word(p.native, P::DRN_SEEKDIR),
                     want_direction, joy(p.native), want_joy);
        return false;
    }
    return true;
}

// drone_calcskill: the skill, the variation, the block counts and the operator's difficulty.
bool check_calculate_skill(Pair &p, const Case &k)
{
    if (!p.run_original(k, "drone_calcskill", true, k.range)) return false;
    const auto want_skill = state_word(p.original, P::DRN_SKILL);
    const auto want_variation = state_word(p.original, P::DRN_SKILLRNDM);
    const auto want_random = rd_long(&p.original.cpu, p.original.symbol("RAND"));
    std::vector<uint16_t> want_counts(Dm::AT_NUM * G::NUM_WRES);
    for (uint32_t i = 0; i < want_counts.size(); ++i)
        want_counts[i] = static_cast<uint16_t>(rd_word(&p.original.cpu, p.original.symbol("atkcnt_t") + 16 * i));
    if (!p.prepare_native(k)) return false;
    gsp_push(&p.native.cpu, kGspBack);
    if (!calculate_drone_skill(&p.native.cpu, p.me(), 0)) return false;
    bool same = state_word(p.native, P::DRN_SKILL) == want_skill &&
                state_word(p.native, P::DRN_SKILLRNDM) == want_variation &&
                rd_long(&p.native.cpu, p.native.symbol("RAND")) == want_random;
    for (uint32_t i = 0; same && i < want_counts.size(); ++i)
        same = static_cast<uint16_t>(rd_word(&p.native.cpu, p.native.symbol("atkcnt_t") + 16 * i)) == want_counts[i];
    if (!same)
        std::fprintf(stderr, "drone_calcskill: control %u round %u variation %d want skill %u variation %u\n", k.control,
                     k.round, static_cast<int32_t>(k.variation) - 2, want_skill, want_variation);
    return same;
}
}

int check_motion()
{
    Pair p;
    if (!p.init()) {
        std::fprintf(stderr, "drone motion: the machines did not start\n");
        return 2;
    }
    const uint32_t xs[] = {R::RING_X_CENTER, R::RING_X_CENTER + 260, R::RING_X_CENTER - 350, R::RING_X_CENTER + 32};
    const uint32_t zs[] = {R::RING_Z_CENTER, R::RING_TOP, R::RING_BOT, R::RING_BOT + 40};
    unsigned cases = 0;

    // Every direction and distance from places across the ring. The table holds six groups of 16
    // words; dirs 12-15 of distance 4 already read past it, and a hang-back distance of 2-3 plus the
    // team ranking reaches 5 and more (5 seen in the final-eight bout), where all of the place comes
    // from the words after the table.
    for (uint32_t x : xs) for (uint32_t z : zs) for (uint32_t direction = 0; direction < 16; ++direction)
        for (uint32_t distance = 0; distance < 10; ++distance) {
            Case k;
            k.opp_x = x;
            k.opp_z = z;
            k.direction = direction;
            k.distance = distance;
            if (!check_place(p, k)) return 1;
            ++cases;
        }

    // The stick toward a place and toward the opponent.
    for (uint32_t x : xs) for (uint32_t z : zs) for (uint32_t range : {0u, 23u, 30u, 70u}) {
        Case k;
        k.me_x = x + 64;
        k.me_z = z - 32;
        k.target_x = x;
        k.target_z = z;
        k.range = range;
        if (!check_seek_stick(p, k)) return 1;
        if (!check_seek_opponent(p, k, false)) return 1;
        k.range = 70;
        if (!check_seek_opponent(p, k, true)) return 1;
        cases += 3;
    }

    // Hanging back: the place search, the stick, the drift; every mode from passive to aggressive,
    // both distances the hanging-back formula draws and the ones the team ranking adds.
    for (uint32_t x : xs) for (uint32_t z : zs) for (uint32_t direction = 0; direction < 16; direction += 3)
        for (uint32_t distance : {0u, 1u, 3u, 4u, 5u, 9u}) for (int32_t behavior : {-3, -2, -1, 1}) {
            Case k;
            k.me_x = x - 48;
            k.me_z = z + 24;
            k.opp_x = x;
            k.opp_z = z;
            k.direction = direction;
            k.distance = distance;
            k.behavior = static_cast<uint32_t>(behavior);
            k.old_stick = 9;
            k.seed = 0x10203040u + cases * 2654435761u;
            k.hcount = cases * 7 + 1;
            if (!check_seek_direction_distance(p, k)) return 1;
            ++cases;
        }

    // The skill for the round: a human, the round's first and later ones, won and lost matches, the
    // operator's easy, default and hard difficulty.
    for (uint32_t control : {P::PTYPE_DRONE, P::PTYPE_PLAYER}) for (uint32_t round : {0u, 2u})
        for (uint32_t variation : {0u, 4u}) for (uint32_t winstreak : {0u, 3u, 0xFFFEu})
            for (uint32_t rounds : {0u, 2u}) for (uint32_t ladder : {0u, 320u})
                for (uint32_t difficulty : {1u, 6u, 10u}) {
                Case k;
                k.control = control;
                k.round = round;
                k.variation = variation;
                k.winstreak = winstreak;
                k.rounds = rounds;
                k.ladder = ladder;
                k.difficulty = difficulty;
                k.pstatus = (cases & 1) ? 1 : 0;
                k.seed = 0x55AA0000u + cases * 1103515245u;
                k.hcount = cases * 13 + 3;
                if (!check_calculate_skill(p, k)) return 1;
                ++cases;
            }

    std::printf("%u drone motion cases matched the original's helpers\n", cases);
    return 0;
}
