// Drone decisions, movement helpers and the code embedded in DRONE.ASM action scripts.
//
// Every tick a drone presses buttons and the stick (DRN_BUT, DRN_JOY; the changes as DRN_BUTDT/UT, DRN_JOYDT/UT -
// what the human players' controls give): from a script of moves (DRN_ACT_p) it runs, a few ticks per step
// (DRN_DELAY). Between scripts it decides: its mode now and then (from hanging back to aggressive; the closest drone
// of a team attacks, the others hang back), blocking an attack coming (by skill, by how often that attack got through
// before), escaping a hold, getting up sooner, and which script next - by its own and its opponent's mode, the
// distance, its wrestler's tables.
//
// The original works in its registers (A6/A7 the old controls, A8 the opponent, A10 the skill x16, B2 the team
// ranking, B3 how many alive on the team, B6/B7 the modes) and the scripts read them: the code here works in the
// machine's registers, its labels the original's.
#include "game/fighter_motion.h"
#include "game/drone_motion.h"
#include "game/drone_script.h"
#include "game/drone_state.h"
#include "game/drone_tables.h"
#include "game/integer_math.h"
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/training.h"
#include <algorithm>
#include <array>
#include <string>
#include <tuple>

#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace Dm = eq::damage;
namespace R = eq::ring;

constexpr uint32_t kPunch = G::PLAYER_PUNCH_VAL, kBlock = G::PLAYER_BLOCK_VAL;  // DRONE.ASM P_M, B_M
constexpr uint32_t kDown = G::MOVE_DOWN << 5, kLeft = G::MOVE_LEFT << 5;        // D_M, L_M: the stick, above them

struct Addr {
    uint32_t process_ptrs, pcnt, current_ladder, ladder, round_tickcount, atkcnt_t;
    uint32_t slhtoss, drn_enterring, drn_opinair, drn_oprun, drn_roll, drn_inair, drn_ontb, drn_run, drn_combo,
        drn_seekclose, drn_oppdead, m_shrtblkr, m_shrtblkrdl;
    uint32_t entry;
} A;

using native::Probe;
using native::hit;
Probe p_tick("drone (C++): a tick"), p_mode("drone (C++): a new mode"), p_getup("drone (C++): getting up sooner"),
    p_block("drone (C++): blocks an attack"), p_missb("drone (C++): misses a block"),
    p_toss("drone (C++): tosses a leaper"), p_push("drone (C++): pushes off a blocker"),
    p_script("drone (C++): a new script"), p_hold_delay("drone (C++): in a hold: waits"),
    p_held_delay("drone (C++): held: waits"), p_code("drone (C++): a script's own code"),
    p_abort("drone (C++): the script aborted"), p_seek_none("drone (C++): no place to hang back at"),
    p_seek_drift("drone (C++): drifts round him"), p_skill("drone (C++): skill for the round"),
    p_chrg("drone (C++): a charge move picked"), p_chkrun_out("drone (C++): chkrun: outside"),
    p_chkrun_bad("drone (C++): chkrun: running is bad here"), p_cd_fire("drone (C++): code: fire the charge"),
    p_cd_run_fire("drone (C++): code: running: close, fire"), p_cd_steer("drone (C++): code: steer the run"),
    p_cd_run_attack("drone (C++): code: attack from the run"), p_cd_oprun("drone (C++): code: run at the runner"),
    p_cd_roll("drone (C++): code: roll away"), p_cd_ontb("drone (C++): code: to the turnbuckle"),
    p_cd_enter("drone (C++): code: enter the ring"), p_cd_taunt("drone (C++): code: taunt");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// The helpers' addresses.
struct Helpers {
    uint32_t sine_t, current_round, pstatus, p1winstreakd, p1rounds;
    uint32_t seek, seek2, seekxz, seekdirdist, calcskill, rand;
} H;
struct Scripts {
    uint32_t rnd, rndrng0, chrg, chkrun;
} S2;

// The stick toward a place (drone_seekxz): 0 when the fighter is within `range` of it on both axes,
// else the MOVE_* bits toward it. Written to the fighter's controls as the original does.
uint32_t seek_stick_impl(gsp_t *c, uint32_t fighter, uint32_t x, uint32_t z, uint32_t range)
{
    const auto beyond = [range](uint32_t delta) {
        const auto value = static_cast<int64_t>(s32(delta));
        const auto magnitude = value < 0 ? -value : value;
        return magnitude > static_cast<int64_t>(range);
    };
    const auto dx = rd_word(c, fighter + P::OBJ_XPOSINT) - x;
    const auto dz = rd_word(c, fighter + P::OBJ_ZPOSINT) - z;
    uint32_t stick = 0;
    if (beyond(dx)) stick = s32(dx) < 0 ? G::MOVE_RIGHT : G::MOVE_LEFT;
    if (beyond(dz)) stick += s32(dz) < 0 ? G::MOVE_DOWN : G::MOVE_UP;
    drone_state(c, fighter).set(DroneWord::stick, stick);
    return stick;
}

// drone_seek2 / drone_seek: toward the opponent.
uint32_t seek_opponent_impl(gsp_t *c, uint32_t fighter, uint32_t opponent, uint32_t range)
{
    return seek_stick_impl(c, fighter, rd_word(c, opponent + P::OBJ_XPOSINT),
                           rd_word(c, opponent + P::OBJ_ZPOSINT), range);
}

// drn_getxz: the place at a direction (0-15) and distance (x20 steps) from the opponent, if it lies
// inside the ring's middle; A2 0 if not (Z). The x offset is read 4 words past the z one, so dirs
// 12-15 of distance 4 already read past the six-group table; hanging back with teammates raises the
// distance to 2-3 plus the ranking (5 and more), and then the whole place comes from the words after
// it, as the original reads them.
DronePlace place_at_impl(gsp_t *c, uint32_t opponent, uint32_t direction, uint32_t distance)
{
    const auto entry = H.sine_t + ((direction + distance * 20) << 4);
    const auto x = rd_word(c, opponent + P::OBJ_XPOSINT) + rd_word(c, entry + 64);
    if (s32(x) < s32(R::RING_X_CENTER - 220) || s32(x) > s32(R::RING_X_CENTER + 220))
        return {false, x, 0};
    const auto z = rd_word(c, opponent + P::OBJ_ZPOSINT) + rd_word(c, entry);
    const bool ok = s32(z) >= s32(R::RING_TOP) && s32(z) <= s32(R::RING_BOT);
    return {ok, x, z};
}

// ---- DRONE.ASM rnd / rndrng0: random numbers - RAND stirred with itself, the beam (HCOUNT) and SP -------------------
uint32_t stir(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A1] = rd_long(c, H.rand);
    r[A1] = r[A1] << (r[A1] & 31) | (r[A1] & 31 ? r[A1] >> (32 - (r[A1] & 31)) : 0);
    r[A14] = rd_word(c, eq::gsp::HCOUNT);
    const uint32_t k = r[A14] & 31;
    r[A1] = k ? r[A1] << k | r[A1] >> (32 - k) : r[A1];
    r[A1] += stack_pointer(c);
    wr_long(c, H.rand, r[A1]);
    return r[A1];
}
// A0: a mask -> A0 = random & mask (Z)
void rnd_leaf(gsp_t *c)
{
    c->r[A0] &= stir(c);
    c->z = c->r[A0] == 0;
}
// A0: X -> A0 = random 0..X (the product's high half)
void rndrng0_leaf(gsp_t *c)
{
    stir(c);
    c->r[A0] += 1;
    store_random_product(c, c->r[A0], c->r[A1]);
}

// The CALLR of rnd / rndrng0: the draw is made at the stack address the original's SP had there
// (see DroneDepth), so no frame is pushed and the address is explicit.
void random_mask(gsp_t *c, uint32_t mask, DroneDepth depth)
{
    draw_random_mask(c, mask, (depth + 1) * 32);
    c->z = c->r[A0] == 0;
}

void random_range(gsp_t *c, uint32_t limit, DroneDepth depth)
{
    draw_zero_to(c, limit, (depth + 1) * 32);
}

// Hanging back: toward the place at the drone's direction and distance from the opponent (DRN_SEEKDIR, _SEEKDIST);
// one outside the ring: the nearest direction either way that isn't (none: the stick let go). There, a passive drone
// drifts round him (the direction a random step or two either way).
// `depth`: the original's return words between the stack in the machine and this routine (see DroneDepth).
bool seek_direction_distance_impl(gsp_t *c, uint32_t fighter, uint32_t opponent, uint32_t old_stick,
                                 uint32_t depth)
{
    const auto state = drone_state(c, fighter);
    uint32_t direction = state.word(DroneWord::seek_direction);
    const uint32_t distance = state.word(DroneWord::seek_distance);
    auto place = place_at_impl(c, opponent, direction, distance);
    if (!place.ok) {
        bool found = false;
        uint32_t other = direction;
        for (uint32_t tries = 7; tries != 0; tries--) {
            direction = (direction + 1) & 15;
            place = place_at_impl(c, opponent, direction, distance);
            if (place.ok) {
                found = true;
                break;
            }
            other = (other - 1) & 15;
            place = place_at_impl(c, opponent, other, distance);
            if (place.ok) {
                direction = other;
                found = true;
                break;
            }
        }
        if (!found) {
            hit(p_seek_none);
            state.set(DroneWord::stick, 0);
            return true;
        }
        state.set(DroneWord::seek_direction, direction);
    }
    if (seek_stick_impl(c, fighter, place.x, place.z, 30) != 0) return true;
    if (s32(state.word(DroneWord::behavior) + 1) >= 0) return true;  // -1: stays
    hit(p_seek_drift);
    state.set(DroneWord::stick, old_stick);
    auto step = draw_random_mask(c, 3, (depth + 1) * 32);
    if (--step == 0) step -= 2;
    if (s32(++step) <= 0) step -= 2;
    state.set(DroneWord::seek_direction, (direction + step) & 15);
    return true;
}

// The drone's skill for the round (DRN_SKILL 0-29): by the ladder's position, a random -2..2 (drawn in the round's
// first), the human side's matches won (lost) and rounds won, the round, the operator's difficulty. The block
// counts start again.
bool calculate_skill_impl(gsp_t *c, uint32_t fighter, uint32_t depth)
{
    constexpr uint32_t kAdjDiff = eq::audit::ADJDIFF;
    const auto control = fighter_word(c, fighter, FighterWord::control_type);
    set_result_flags(c, control);
    if (!control) return true;  // a human
    hit(p_skill);
    const auto state = drone_state(c, fighter);
    auto variation = state.word(DroneWord::skill_variation);
    uint32_t round = rd_word(c, H.current_round) - 1;
    if (s32(round) <= 0) {
        variation = draw_zero_to(c, 4, (depth + 1) * 32) - 2;
        state.set(DroneWord::skill_variation, variation);
    }
    uint32_t skill = static_cast<uint32_t>(s32(rd_long(c, A.current_ladder) - A.ladder) >> 5);
    skill += static_cast<uint32_t>(s32(skill) >> 1) + variation;
    const uint32_t side = (rd_word(c, H.pstatus) & 1) ? 0 : 16;
    uint32_t won = rd_word(c, H.p1winstreakd + side);
    if (s32(won) >= 0) skill += won <<= 1;
    skill += won <<= 1;  // (the original's two shifts: 6 per match won, 2 per one lost)
    won = rd_word(c, H.p1rounds + side);
    skill += won;
    skill += won <<= 1;
    skill -= round <<= 1;
    if (!call_cpp<read_adjustment>(c, {{A0, kAdjDiff}}, depth + 1)) return false;
    skill += (c->r[A0] - 2) << 1;
    if (s32(skill) < 0) skill = 0;
    gsp_sub(c, skill, 29, 0);
    if (static_cast<int32_t>(skill) > 29) skill = 29;
    state.set(DroneWord::skill, skill);
    set_result_flags(c, Dm::AT_NUM * G::NUM_WRES);
    for (uint32_t count = Dm::AT_NUM * G::NUM_WRES, at = A.atkcnt_t; count != 0; count--, at += 16)
        wr_word(c, at, 0);
    c->r[A0] = 0;
    return true;
}

// What the code blocks of a drone script get instead of the scratch registers: the tick's state,
// explicit. `depth` is the original's stack depth at the tick's entry (see DroneDepth): the draws
// mix it into RAND, so their address is computed from it and never from a pushed frame. `back` is a
// script continuation the interpreter saved in A9; a block that the original leaves in A1 asks for
// it with publish_back.
struct DroneTick {
    gsp_t *c;
    uint32_t fighter;
    DroneDepth depth;
    uint32_t opponent;
    uint32_t own_mode, opponent_mode;
    uint32_t teammates, rank;
    uint32_t skill16;
    uint32_t buttons, stick;
    uint32_t cursor;
    uint32_t back;
    bool publish_back;

    // The stack address of a RAND draw this tick makes `extra` calls below the block's entry.
    uint32_t draw_offset_bits(uint32_t extra = 0) const { return (depth + 1 + extra) * 32; }
};
using DroneHandler = std::optional<uint32_t> (*)(DroneTick &);

// The bridge for the entrances that still arrive in the machine's registers (the native entry at a
// block's original address): the tick itself works in the context.
DroneTick tick_from_registers(gsp_t *c)
{
    uint32_t *r = c->r;
    return {c, r[A13], 0, r[A8], r[B0 + 6], r[B0 + 7], r[B0 + 3], r[B0 + 2], r[A10], r[A6], r[A7], r[A9], r[A9], false};
}

// ---- drone_chrg: a charge move (two per wrestler, one at random) unless one is charging ----------------------------
void chrg(DroneTick &t)
{
    uint32_t *r = t.c->r;
    const auto state = drone_state(t.c, t.fighter);
    if ((r[A14] = state.word(DroneWord::charge_buttons)) != 0) return;
    hit(p_chrg);
    // The draw is the CALLR rnd below this call: its stack address is named, not pushed.
    const auto pick = draw_random_mask(t.c, 0x20, t.draw_offset_bits(1));
    const auto charge = read_drone_charge(t.c, fighter_word(t.c, t.fighter, FighterWord::character), pick >> 5);
    if (!charge) return;
    state.set(DroneWord::charge_buttons, r[A0] = static_cast<uint32_t>(charge->buttons));
    state.set(DroneWord::charge_ticks, r[A0] = static_cast<uint32_t>(charge->delay));
    r[A1] = charge->source + 32;
    state.set_command(DroneCursor::charged_action, r[A1]);
}

// ---- drone_chkrun (DS_CALL): the cursor past the script's run buttons if running would be bad here -----------------
void chkrun(DroneTick &t)
{
    uint32_t *r = t.c->r;
    const auto my = [&](uint32_t f) { return rd_word(t.c, t.fighter + f); };
    r[A0] = my(P::OBJ_XPOSINT);
    r[A1] = my(P::OBJ_ZPOSINT);
    r[A2] = fighter_word(t.c, t.fighter, FighterWord::facing);
    const int32_t x = s32(r[A0]);
    bool bad;
    if ((r[A14] = fighter_word(t.c, t.fighter, FighterWord::ring_level)) == 0) {  // in the ring: not at one down, nor one near in z but far in x
        bad = t.opponent_mode != P::MODE_ONGROUND && s32(r[A1] = fighter_target(t.c, t.fighter, TargetField::z)) < 70 &&
              s32(r[A1] -= 30) > 0 && s32(r[A0] = fighter_target(t.c, t.fighter, TargetField::x)) < 150;
    } else {  // outside: not into the crowd, nor into the ring's side
        hit(p_chkrun_out);
        const int32_t z = s32(r[A1]);
        const bool beside = z >= s32(R::RING_TOP - 10) && z <= s32(R::RING_BOT + 10);
        const int32_t cx = s32(R::RING_X_CENTER);
        if ((r[A2] >> G::PLAYER_RIGHT_BIT) & 1)
            bad = x >= cx + 500 || (beside && x < cx && x >= cx - 300);
        else
            bad = x <= cx - 500 || (beside && x > cx && x <= cx + 300);
    }
    if (bad) {
        hit(p_chkrun_bad);
        t.cursor += 32;
    }
}

// ---- the scripts' own code (DS_CODE .. DS_CODEEND: entered and left by EXGPC A9) -----------------------------------
struct ScriptReturns {
    uint32_t yoko_charge, bam_charge, doink_charge, run_charge;
    uint32_t seek_again, seek_exit, seek_close_again, seek_close_exit, retreat_again, retreat_exit;
    uint32_t steer_run, run_attack, abort_run, break_run, enter_from_run, seek_from_run;
    uint32_t ignore_runner, chase_runner, roll_again, roll_exit;
    uint32_t climb_again, climb_exit, jump_down, climb_down, climb_enter_ring;
    uint32_t airborne_again, airborne_exit, opponent_airborne_again, opponent_airborne_exit, opponent_airborne_run;
    uint32_t enter_again, enter_buttons, enter_exit, taunt_exit, approach_again, approach_exit;
} resume;

uint32_t my(gsp_t *c, uint32_t f) { return rd_word(c, c->r[A13] + f); }
uint32_t his(gsp_t *c, uint32_t f) { return rd_word(c, c->r[A8] + f); }
uint32_t absd(uint32_t a, uint32_t b) { return s32(a - b) < 0 ? b - a : a - b; }

// drone_chrg's scripts: #yok aggressive; #bam / #dnk2 fire the charge; #run fires it when close.
std::optional<uint32_t> drone_yok(DroneTick &t)
{
    drone_state(t.c, t.fighter).set(DroneWord::behavior, 1);
    return resume.yoko_charge;
}
std::optional<uint32_t> drone_fire(DroneTick &t, uint32_t next_word)
{
    hit(p_cd_fire);
    drone_state(t.c, t.fighter).set(DroneWord::charge_buttons, 0);
    return next_word;
}
std::optional<uint32_t> drone_bam(DroneTick &t) { return drone_fire(t, resume.bam_charge); }
std::optional<uint32_t> drone_doink(DroneTick &t) { return drone_fire(t, resume.doink_charge); }
std::optional<uint32_t> drone_run_charge(DroneTick &t)
{
    const auto their_x = rd_word(t.c, t.opponent + P::OBJ_XPOSINT);
    if (absd(rd_word(t.c, t.fighter + P::OBJ_XPOSINT), their_x) < 150) {
        const auto their_z = rd_word(t.c, t.opponent + P::OBJ_ZPOSINT);
        if (absd(rd_word(t.c, t.fighter + P::OBJ_ZPOSINT), their_z) < 40) {
            hit(p_cd_run_fire);
            drone_state(t.c, t.fighter).set(DroneWord::charge_buttons, 0);
        }
    }
    return resume.run_charge;
}
// drn_combo: switch to the wrestler's combo script.
std::optional<uint32_t> drone_combo(DroneTick &t)
{
    const auto script = read_drone_character_script(t.c, DroneFighterScript::combo,
                                                    fighter_word(t.c, t.fighter, FighterWord::character));
    t.publish_back = true;  // the original leaves the continuation in A1 here
    return script.script;
}
// drn_seek / drn_seekclose: to him (beside him, 32 off), a tick at a time - not in another mode. The
// original goes on when the draw is non-zero (jrz #x after callr rnd) and again while the stick is
// set; the draw is one call below the block's entry, so RAND keeps its stack address.
bool may_seek(DroneTick &t)
{
    if (t.own_mode != 0 && t.own_mode != P::MODE_BLOCK) return false;
    return draw_random_mask(t.c, 0x3F, t.draw_offset_bits()) != 0;
}
std::optional<uint32_t> drone_seek(DroneTick &t)
{
    if (may_seek(t) && seek_opponent_impl(t.c, t.fighter, t.opponent, 70) != 0) return resume.seek_again;
    return resume.seek_exit;
}
std::optional<uint32_t> drone_seek_close(DroneTick &t)
{
    if (may_seek(t)) {
        const auto mine = rd_word(t.c, t.fighter + P::OBJ_XPOSINT);
        const auto their_x = rd_word(t.c, t.opponent + P::OBJ_XPOSINT);
        auto offset = 32;
        if (s32(mine) < s32(their_x)) offset = 0u - offset;
        if (seek_stick_impl(t.c, t.fighter, their_x + offset, rd_word(t.c, t.opponent + P::OBJ_ZPOSINT), 23) != 0)
            return resume.seek_close_again;
    }
    return resume.seek_close_exit;
}
// drn_retreat: far off, a tick at a time; 1 in 32 to stop.
std::optional<uint32_t> retreat_lp(DroneTick &t)
{
    if (!seek_direction_distance_impl(t.c, t.fighter, t.opponent, t.stick, t.depth + 1)) return std::nullopt;
    return resume.retreat_again;
}
std::optional<uint32_t> drone_retreat(DroneTick &t)
{
    drone_state(t.c, t.fighter).set(DroneWord::seek_distance, 4);
    return retreat_lp(t);
}
std::optional<uint32_t> drone_retreat_stop(DroneTick &t)
{
    if (draw_random_mask(t.c, 0x1F, t.draw_offset_bits()) != 0) return retreat_lp(t);
    return resume.retreat_exit;
}
// drn_run: running - steer at him (#rsk), break off (#brkrun), go round to the ring (#ering, #brkseek) or attack.
std::optional<uint32_t> drone_run_rsk(DroneTick &t)
{
    hit(p_cd_steer);
    const auto stick = seek_opponent_impl(t.c, t.fighter, t.opponent, 10);
    drone_state(t.c, t.fighter).set(DroneWord::stick, stick & ~(G::MOVE_LEFT | G::MOVE_RIGHT));
    return resume.steer_run;
}
std::optional<uint32_t> drone_drn_run(DroneTick &t)
{
    const auto my = [&](uint32_t f) { return rd_word(t.c, t.fighter + f); };
    const auto his = [&](uint32_t f) { return rd_word(t.c, t.opponent + f); };
    const uint32_t b7 = t.opponent_mode;
    if (t.own_mode != P::MODE_RUNNING && t.own_mode != P::MODE_BOUNCING) return resume.abort_run;
    if (draw_random_mask(t.c, 0x1FF, t.draw_offset_bits()) == 0) return resume.break_run;
    const auto a4 = my(P::OBJ_XVEL + 16) << 3;  // where we both will be
    const auto a1_raw = his(P::OBJ_XVEL + 16) << 5;
    // move *a13(OBJ_XPOSINT),a1 / add a4,a1 / move a1,a3: where we will be is left in a3, and the walk's
    // set_velocities reads a3 (it does not load it on the opponent-down path) for its backing-up Z check.
    const auto target_x = my(P::OBJ_XPOSINT) + a4;
    t.c->r[A3] = target_x;
    const auto a0_raw = his(P::OBJ_XPOSINT) + a1_raw - target_x;
    const auto a1 = a4 ^ a0_raw;  // negative: running away from him
    const auto dist = s32(a0_raw) < 0 ? 0u - a0_raw : a0_raw;
    auto a2 = fighter_target(t.c, t.fighter, TargetField::z);
    if (fighter_word(t.c, t.fighter, FighterWord::ring_level) != 0) {  // outside
        if (s32(dist) > 300) return resume.enter_from_run;
        if (s32(a1) < 0) return resume.break_run;
        if (s32(a2 -= 30) > 0) return resume.seek_from_run;
    } else {
        const bool rope = s32(a4) < 0 ? s32(target_x) <= s32(R::RING_X_CENTER - 210)
                                      : s32(target_x) >= s32(R::RING_X_CENTER + 210);
        if (rope && s32(fighter_word(t.c, t.opponent, FighterWord::getup_time)) <= 0 && b7 != P::MODE_ONGROUND &&
            s32(dist) <= 300 && (b7 == P::MODE_RUNNING || s32(dist) <= 180) && s32(a2) < 90)
            return resume.break_run;  // into the ropes with him near: break off
        if (s32(a1) < 0) return drone_run_rsk(t);
    }
    if (b7 == P::MODE_INAIR2) return resume.break_run;
    if (s32(a2 -= 30) > 0 || s32(dist) > 250) return drone_run_rsk(t);
    const auto rnd = draw_zero_to(t.c, 120, t.draw_offset_bits());
    if (s32(dist) > s32(rnd + 130)) return drone_run_rsk(t);
    if (b7 == P::MODE_PUPPET2 || b7 == P::MODE_PUPPET || b7 == P::MODE_HEADHELD || b7 == P::MODE_HEADHOLD ||
        b7 == P::MODE_ATTACHED)
        return resume.break_run;
    const auto state = drone_state(t.c, t.fighter);
    if (state.word(DroneWord::charge_buttons) != 0 && s32(state.word(DroneWord::charge_ticks)) <= 0) {
        hit(p_cd_fire);
        state.set(DroneWord::charge_buttons, 0);
        return resume.abort_run;
    }
    hit(p_cd_run_attack);
    return resume.run_attack;  // an attack from the run
}
// drn_oprun: he runs at us - run at him too (unless 7 in 8, or he isn't coming in a line).
std::optional<uint32_t> drone_oprun(DroneTick &t)
{
    const auto my = [&](uint32_t f) { return rd_word(t.c, t.fighter + f); };
    const auto his = [&](uint32_t f) { return rd_word(t.c, t.opponent + f); };
    if (draw_random_mask(t.c, 7, t.draw_offset_bits()) == 0) {
        const auto dx = his(P::OBJ_XPOSINT) - my(P::OBJ_XPOSINT);
        const auto line = his(P::OBJ_XVEL + 16) ^ dx;
        const auto dist = s32(dx) < 0 ? 0u - dx : dx;
        const auto z = fighter_target(t.c, t.fighter, TargetField::z);
        if (s32(z) <= s32(dist) &&
            (s32(line) < 0 || s32(fighter_word(t.c, t.opponent, FighterWord::getup_time)) > 0)) {
            hit(p_cd_oprun);
            return resume.chase_runner;
        }
    }
    return resume.ignore_runner;
}
// drn_roll: on the ground with him near - roll away from him, 1 in 128 to stop; then block while standing.
std::optional<uint32_t> drone_roll_strt(DroneTick &t)
{
    if (t.own_mode == P::MODE_ONGROUND &&
        s32(fighter_target(t.c, t.fighter, TargetField::x)) <= 150 &&
        s32(fighter_target(t.c, t.fighter, TargetField::z)) <= 70) {
        const auto stick = seek_opponent_impl(t.c, t.fighter, t.opponent, 0);
        if (stick != 0) {
            hit(p_cd_roll);
            drone_state(t.c, t.fighter).set(DroneWord::stick, stick ^ 3);  // up and down swapped: away
            if (draw_random_mask(t.c, 0x7F, t.draw_offset_bits()) != 0) return resume.roll_again;
        }
    }
    return resume.roll_exit;
}
std::optional<uint32_t> drone_roll(DroneTick &t)
{
    chrg(t);  // the original's own call: the charge pick comes first
    return drone_roll_strt(t);
}
// drn_climbtb / drn_ontb: to the near turnbuckle (pushed into it), climb, jump or get down; out: enter the ring.
std::optional<uint32_t> drone_climbtb(DroneTick &t)
{
    if (s32(t.teammates - 1) > 0 && draw_random_mask(t.c, 1, t.draw_offset_bits()) != 0) return resume.climb_exit;
    return resume.climb_again;
}
std::optional<uint32_t> drone_ontb(DroneTick &t)
{
    auto opponent_mode = t.opponent_mode;
    if (t.own_mode == P::MODE_ONTURNBKL) {
        if (opponent_mode == P::MODE_ONTURNBKL) return resume.climb_down;  // he's up too: down
        t.buttons = 0;  // jump (the button's press seen)
        return resume.jump_down;
    }
    if (fighter_word(t.c, t.fighter, FighterWord::ring_level) != 0) return resume.climb_enter_ring;
    if (fighter_word(t.c, t.fighter, FighterWord::character) == 3 &&
        fighter_word(t.c, t.opponent, FighterWord::ring_level) != 0)
        return resume.climb_exit;  // Yokozuna: not at one outside
    if (opponent_mode == P::MODE_ONTURNBKL || opponent_mode == P::MODE_INAIR2) return resume.climb_exit;
    hit(p_cd_ontb);
    const auto mine_x = rd_word(t.c, t.fighter + P::OBJ_XPOSINT);
    const auto centre_x = s32(mine_x) > s32(R::RING_X_CENTER) ? R::RING_X_CENTER + 225 : R::RING_X_CENTER - 225;
    if (seek_stick_impl(t.c, t.fighter, centre_x, R::RING_TOP, 32) == 0)  // there: push into it
        seek_stick_impl(t.c, t.fighter, centre_x, R::RING_TOP - 10, 0);
    if (s32(fighter_target(t.c, t.fighter, TargetField::x)) > 120 ||
        s32(fighter_target(t.c, t.fighter, TargetField::z)) > 70)
        return resume.climb_again;
    return resume.climb_exit;
}
// drn_inair: in the air: steer at him.
std::optional<uint32_t> drone_inair(DroneTick &t)
{
    seek_opponent_impl(t.c, t.fighter, t.opponent, 0);
    if (t.own_mode == P::MODE_INAIR2) return resume.airborne_again;
    return resume.airborne_exit;
}
// drn_opinair: he is in the air - run away (half the time), or wait till he comes down near and jump up.
std::optional<uint32_t> drone_opinair_wait(DroneTick &t)
{
    if (t.opponent_mode != P::MODE_INAIR2) return resume.opponent_airborne_exit;
    return resume.opponent_airborne_again;
}
std::optional<uint32_t> drone_opinair(DroneTick &t)
{
    if (draw_random_mask(t.c, 1, t.draw_offset_bits()) != 0) return resume.opponent_airborne_run;
    return drone_opinair_wait(t);
}
std::optional<uint32_t> drone_opinair_close(DroneTick &t)
{
    const auto x = fighter_target(t.c, t.fighter, TargetField::x);
    const auto z = fighter_target(t.c, t.fighter, TargetField::z);
    if (s32(z < x ? x : z) > 150) return drone_opinair_wait(t);
    return resume.opponent_airborne_exit;
}
// drn_enterring: outside with him in: to the nearest way in (the side, or the top / bottom edge), then all buttons.
std::optional<uint32_t> drone_enterring(DroneTick &t)
{
    if (fighter_word(t.c, t.opponent, FighterWord::ring_level) != 0 ||
        fighter_word(t.c, t.fighter, FighterWord::ring_level) == 0)
        return resume.enter_exit;
    auto target_x = R::RING_X_CENTER - 260;
    auto target_z = R::RING_Z_CENTER;
    const auto mine_x = rd_word(t.c, t.fighter + P::OBJ_XPOSINT);
    if (s32(mine_x) > s32(target_x) && (target_x = R::RING_X_CENTER + 260, s32(mine_x) < s32(target_x))) {
        const auto mine_z = rd_word(t.c, t.fighter + P::OBJ_ZPOSINT);
        target_x = R::RING_X_CENTER;
        target_z = R::RING_TOP - 10;
        if (s32(mine_z) > s32(target_z)) target_z = R::RING_BOT + 10;
    }
    if (seek_stick_impl(t.c, t.fighter, target_x, target_z, 10) != 0) return resume.enter_again;
    hit(p_cd_enter);
    return resume.enter_buttons;
}
// drn_taunt: with him far (z 100+, x within 300): a taunt - its risk bonus for 6 s.
std::optional<uint32_t> drone_taunt(DroneTick &t)
{
    const auto mine_z = rd_word(t.c, t.fighter + P::OBJ_ZPOSINT);
    const auto their_z = rd_word(t.c, t.opponent + P::OBJ_ZPOSINT);
    const auto they_x = rd_word(t.c, t.opponent + P::OBJ_XPOSINT);
    const auto mine_x = rd_word(t.c, t.fighter + P::OBJ_XPOSINT);
    if (s32(their_z - mine_z) >= 100 && s32(absd(they_x, mine_x)) <= 300) {
        hit(p_cd_taunt);
        wr_word(t.c, t.fighter + P::RISK, 0x8000 + 6 * 60);
        t.c->r[A0] = read_drone_character_script(t.c, DroneFighterScript::taunt,
                                                 fighter_word(t.c, t.fighter, FighterWord::character)).script;
        const Frame f(t.c);  // CALLA change_anim1a, a compatibility callee
        if (!change_anim1a(t.c)) return std::nullopt;
    }
    return resume.taunt_exit;
}
// drn_oppdead: walk up to the dead one (the Undertaker closer: 32, else 90; through him), then punch.
std::optional<uint32_t> drone_oppdead(DroneTick &t)
{
    drone_state(t.c, t.fighter).set(DroneWord::seek_direction, 0);
    drone_state(t.c, t.fighter).set(DroneWord::seek_distance, 0);
    if (!seek_direction_distance_impl(t.c, t.fighter, t.opponent, t.stick, t.depth + 1)) return std::nullopt;
    return resume.approach_again;
}
std::optional<uint32_t> drone_oppdead_close(DroneTick &t)
{
    auto limit = 32;
    if (fighter_word(t.c, t.fighter, FighterWord::character) != 2) limit = 90;
    if (s32(fighter_target(t.c, t.fighter, TargetField::distance)) > s32(limit)) {
        const auto mode = rd_word(t.c, t.opponent + P::ANIMODE) | N::MODE_OVERLAP;
        fighter_track(t.c, t.opponent, FighterTrack::main).write(TrackWord::mode, mode);
        if (drone_state(t.c, t.fighter).word(DroneWord::stick) != 0) return drone_oppdead(t);
    }
    return resume.approach_exit;
}

// The reference's entry at a block's original address: the machine arrives with the block's state in
// its registers (EXGPC's convention), the adapter builds the context and publishes the cursor back.
template<DroneHandler Action>
int tick_code_entry(gsp_t *c)
{
    auto t = tick_from_registers(c);
    const auto next = Action(t);
    c->r[A6] = t.buttons;
    if (!next) return 1;
    if (t.publish_back) c->r[A1] = t.back;
    c->r[A9] = *next;
    set_program_counter(c, t.back);
    return 1;
}

struct ScriptCode {
    uint32_t address;
    DroneHandler tick;
    gsp_native_fn original;
    const char *name;
};
std::array<ScriptCode, 22> script_code;

// The block runs on the tick's context: one place builds it, the blocks never read the scratch
// registers for state, and the cursor comes back in the context.
bool execute_script_code(DroneTick &t, uint32_t address)
{
    for (const auto &site : script_code) {
        if (address != site.address) continue;
        const auto next = site.tick(t);
        if (t.c->stop || !next) return false;
        t.c->r[A9] = t.cursor = *next;
        return true;
    }
    t.c->r[A9] = kGspBack;
    return run_unbound_drone_action(t.c, address, DroneAction::code);
}

bool run(gsp_t *c, uint32_t fighter, DroneDepth depth)
{
    uint32_t *r = c->r;
    const uint32_t me = fighter;
    const auto state = drone_state(c, me);
    const auto my = [&](uint32_t f) { return rd_word(c, me + f); };
    if (training_match()) {
        // Neutral controls also discard a held input from an older training save.
        for (auto field : {P::DRN_BUT, P::DRN_BUTDT, P::DRN_BUTUT, P::DRN_BUTCHRG,
                           P::DRN_JOY, P::DRN_JOYDT, P::DRN_JOYUT}) wr_word(c, me + field, 0);
        return true;
    }
    hit(p_tick);

    // The tick's state, in one place: the code blocks of the scripts read these fields, not the machine's
    // registers. A0-A5 and A14 stay the working registers the original keeps between its labels.
    DroneTick t{};
    t.c = c;
    t.fighter = me;
    t.depth = depth;
    t.buttons = state.word(DroneWord::buttons);
    t.stick = state.word(DroneWord::stick);
    r[A14] = A.process_ptrs + 32 * fighter_target(c, me, TargetField::slot);
    t.opponent = r[A8] = wrestler_at_slot(c, r[A14]);
    t.skill16 = r[A10] = state.word(DroneWord::skill) << 4;
    t.own_mode = r[B0 + 6] = fighter_word(c, me, FighterWord::mode);
    t.opponent_mode = r[B0 + 7] = fighter_word(c, t.opponent, FighterWord::mode);

    // the team: how many alive (t.teammates), how many of them nearer the same opponent (t.rank)
    t.rank = 0;
    t.teammates = 0;
    for (uint32_t slot = 0; slot < G::NUM_WRES; slot++) {
        r[A3] = wrestler_at_slot(c, A.process_ptrs + 32 * slot);
        if (!r[A3]) continue;
        if (fighter_word(c, r[A3], FighterWord::team) != fighter_word(c, me, FighterWord::team)) continue;
        if (fighter_word(c, r[A3], FighterWord::mode) == P::MODE_DEAD) continue;
        t.teammates++;
        if (fighter_target(c, r[A3], TargetField::slot) != fighter_target(c, me, TargetField::slot)) continue;
        if (s32(fighter_target(c, me, TargetField::distance)) > s32(fighter_target(c, r[A3], TargetField::distance)))
            t.rank++;
    }
    if (t.rank != 0) {  // not the nearest: hang back (-3)
        if ((t.cursor = state.saved_command(DroneCursor::action)) != 0) goto ffx;
        r[A0] = state.word(DroneWord::behavior);
        state.set(DroneWord::behavior, r[A1] = static_cast<uint32_t>(-3));
        if ((r[A0] += 3) != 0) goto newmdm3;
        goto ffx;
    }
    if ((r[A0] = state.word(DroneWord::behavior) + 3) == 0) goto newmd;
ffx:  // a new mode now and then
    if ((r[A0] = rd_word(c, A.pcnt) << 27) != 0) goto nomdchk;
    random_mask(c, 3, depth);
    if (r[A0] != 0) goto nomdchk;
    if (s32(r[A0] = state.word(DroneWord::behavior) + 3) <= 0) goto newmdm3;
newmd:
    hit(p_mode);
    r[A0] = 1;
    r[A1] = rd_long(c, A.current_ladder);
    if (r[A1] != A.ladder) {  // not the first match of the ladder: more aggressive with skill
        r[A0] = 3;
        if (s32(t.skill16) > 13 * 16) r[A0]++;
    }
    random_range(c, r[A0], depth);
    state.set(DroneWord::behavior, r[A0] -= 2);  // -2 to 2
    if ((t.cursor = state.saved_command(DroneCursor::action)) == 0) state.set(DroneWord::stick, r[A0] = 0);
newmdm3:  // which side of the opponent, how far
    r[A2] = 4;
    r[A0] = my(P::OBJ_XPOSINT);
    r[A1] = rd_word(c, t.opponent + P::OBJ_XPOSINT);
    if (s32(r[A0] -= r[A1]) < 0) r[A2] = 12;
    state.set(DroneWord::seek_direction, r[A2]);
    random_range(c, 4, depth);
    if ((r[A1] = state.word(DroneWord::behavior) + 3) == 0) {  // hanging back: 3-4 or 4-5, further by the ranking
        r[A0] = (r[A0] & 1) + 2;
        r[A14] = t.rank;
        r[A0] += r[A14];
    }
    state.set(DroneWord::seek_distance, r[A0]);
nomdchk:  // passive: keeps its distance
    if (s32(r[A0] = state.word(DroneWord::behavior)) < 0 && t.own_mode == 0 &&
        (t.cursor = state.saved_command(DroneCursor::action)) == 0)
        if (!seek_direction_distance_impl(c, me, t.opponent, t.stick, depth + 1)) return false;
    if ((r[A0] = state.word(DroneWord::charge_buttons)) != 0)
        state.set(DroneWord::charge_ticks, r[A0] = state.word(DroneWord::charge_ticks) - 1);
    // down: gets up sooner, by skill
    if (s32(r[A2] = fighter_word(c, me, FighterWord::getup_time)) > 0) {
        random_range(c, 99, depth);
        r[A1] = read_drone_rule(c, DroneRule::getup, t.skill16 >> 4);
        if (s32(r[A0]) < s32(r[A1])) {
            hit(p_getup);
            if (s32(r[A2] -= 5) < 0) r[A2] = 0;
            set_fighter_word(c, me, FighterWord::getup_time, r[A2]);
        }
        goto dsabt;
    }
    if (s32(r[A0] = state.word(DroneWord::delay) - 1) > 0) {
        state.set(DroneWord::delay, r[A0]);
        goto x;
    }
    // an attack coming: block it?
    r[A4] = fighter_word(c, t.opponent, FighterWord::attack_time);
    r[A5] = rd_word(c, A.round_tickcount);
    if (s32(r[A4] -= r[A5]) < 0) goto noblk;
    r[A1] = 50;
    r[A2] = fighter_word(c, t.opponent, FighterWord::attack_type);
    if (r[A2] == Dm::AT_PUSH) goto noblk;
    if (r[A2] != Dm::AT_MSL) {
        if (s32(r[A0] = fighter_target(c, me, TargetField::x)) > 180) goto noblk;
        r[A1] = 100;
    }
    if (s32(r[A0] = fighter_target(c, me, TargetField::z)) > s32(r[A1])) goto noblk;
    if (s32(r[A14] = fighter_word(c, t.opponent, FighterWord::getup_time)) > 0) goto noblk;
    if (t.opponent_mode == P::MODE_INAIR2) goto noblk;
    if ((t.buttons >> G::PLAYER_BLOCK_BIT) & 1) goto x;
    r[A2] = fighter_word(c, t.opponent, FighterWord::attack_type);
    r[A0] = fighter_word(c, me, FighterWord::roster_slot);
    r[A3] = static_cast<uint32_t>(s32(r[A0]) * s32(Dm::AT_NUM)) + r[A2];
    r[A3] = (r[A3] << 4) + A.atkcnt_t;  // the misses so far against this attack
    if ((r[A2] = rd_word(c, r[A3])) >= 10) r[A2] = 9;
    r[A2] = read_drone_rule(c, DroneRule::misses, r[A2]);
    r[A14] = (t.teammates - 1) << 5;
    r[A2] -= r[A14];  // less with more on the team
    random_range(c, 99, depth);
    r[A1] = read_drone_rule(c, DroneRule::block, t.skill16 >> 4) + r[A2];
    if (s32(r[A0]) >= s32(r[A1])) {
        hit(p_missb);
        set_fighter_word(c, t.opponent, FighterWord::attack_time, r[A5]);  // the attack is let through
        wr_word(c, r[A3], r[A0] = rd_word(c, r[A3]) + 1);
        goto noblk;
    }
    if (s32(r[A4]) < 15) r[A4] = 15;
    r[A2] = fighter_word(c, t.opponent, FighterWord::attack_type);
    if (r[A2] == Dm::AT_LEAPING) {
        random_range(c, t.skill16 >> 6, depth);
        if (r[A0] != 0) {
            hit(p_toss);
            set_fighter_word(c, t.opponent, FighterWord::attack_time, r[A5]);
            t.cursor = A.slhtoss;
            goto newsc;
        }
    }
    hit(p_block);
    state.set(DroneWord::delay, r[A4]);
    state.set(DroneWord::buttons, r[A0] = kBlock);
    if (r[A2] != Dm::AT_PUPPET) goto dsabt;
    r[A0] = kBlock + kLeft + kDown;  // against a hip toss
    r[A3] = r[A4];
    t.cursor = 0;
    goto setbx;
noblk:  // a new script
    if ((t.cursor = state.saved_command(DroneCursor::action)) != 0) goto cact;
    r[A2] = 0;
    if (t.own_mode == P::MODE_BLOCK && !((t.buttons >> G::PLAYER_PUNCH_BIT) & 1)) {
        random_range(c, 7, depth);
        if (r[A0] == 0 && s32(r[A0] = fighter_target(c, me, TargetField::x)) <= 110 &&
            s32(r[A0] = fighter_target(c, me, TargetField::z)) <= 40) {
            hit(p_push);
            state.set(DroneWord::buttons, r[A2] = kPunch + kBlock);
            goto x;
        }
    }
    state.set(DroneWord::buttons, r[A2]);
    if (t.own_mode != 0) goto doact;
    if ((r[A0] = fighter_word(c, me, FighterWord::ring_level)) != 0 &&
        (r[A0] = fighter_word(c, t.opponent, FighterWord::ring_level)) == 0) {
        t.cursor = A.drn_enterring;
        goto newsc;
    }
    if (s32(r[A3] = state.word(DroneWord::behavior)) <= -3) goto pass;
    if (t.opponent_mode == P::MODE_ONGROUND) goto doact;
    if (t.opponent_mode == P::MODE_INAIR2) {
        t.cursor = A.drn_opinair;
        goto newsc;
    }
    if (t.opponent_mode == P::MODE_RUNNING && s32(r[A0] = fighter_target(c, me, TargetField::x)) > 80) {
        t.cursor = A.drn_oprun;
        goto newsc;
    }
    r[A0] = fighter_word(c, t.opponent, FighterWord::attack_time);
    r[A1] = rd_word(c, A.round_tickcount);
    if (s32(r[A0] = r[A0] - r[A1] + 15) >= 0) goto doact;
    if (s32(r[A3]) < 0) goto pass;
    random_mask(c, s32(t.skill16) > 22 * 16 ? 7 : 0x1F, depth);
    if (r[A0] == 0) goto doactpup;
pass:  // every 16 ticks: attack one in its face, now and then any
    if ((r[A0] = (rd_word(c, A.pcnt) + 1) << 28) != 0) goto x;
    r[A1] = fighter_target(c, me, TargetField::x);
    r[A14] = fighter_target(c, me, TargetField::z);
    if (s32(r[A14]) < s32(r[A1])) r[A14] = r[A1];
    if (s32(r[A14]) < 70) goto doactpup;
    if (s32(r[A0] = state.word(DroneWord::behavior) + 3) <= 0) goto x;
    r[A1] = rd_long(c, A.current_ladder);
    if (r[A1] != A.ladder) {
        random_mask(c, 0xF, depth);
        if (r[A0] == 0) goto doactpup;
    }
    if (t.opponent_mode == 0) goto x;
doactpup:  // not at one held
    r[A0] = t.opponent_mode - P::MODE_PUPPET2;
    if (r[A0] == 0 || (r[A0] -= P::MODE_PUPPET - P::MODE_PUPPET2) == 0 ||
        t.opponent_mode == P::MODE_HEADHELD || t.opponent_mode == P::MODE_HEADHOLD ||
        t.opponent_mode == P::MODE_ATTACHED)
        goto x;
doact:
    if (t.own_mode == P::MODE_HEADHELD) goto slctscrpt;
    if (t.own_mode == P::MODE_ONGROUND) {
        t.cursor = A.drn_roll;
        goto newsc;
    }
    if (t.own_mode == P::MODE_INAIR2) {
        t.cursor = A.drn_inair;
        goto newsc;
    }
    if (t.own_mode == P::MODE_ONTURNBKL) {
        t.cursor = A.drn_ontb;
        goto newsc;
    }
    if (t.own_mode == P::MODE_DEAD) {  // random buttons
        random_mask(c, 7, depth);
        goto butx;
    }
    if (((r[A0] = my(P::ANIMODE)) >> N::MODE_UNINT_BIT) & 1) goto x;  // (#unint)
    if (t.own_mode == P::MODE_RUNNING) {
        t.cursor = A.drn_run;
        goto newsc;
    }
    if (t.own_mode == P::MODE_HEADHOLD) {
        state.set(DroneWord::charge_buttons, r[A0] = 0);
        r[A3] = t.opponent;
        if (combo_available(c, me)) {
            t.cursor = A.drn_combo;
            goto newsc;
        }
    }
    if ((r[A0] = state.word(DroneWord::charge_buttons)) != 0 && s32(r[A0] = state.word(DroneWord::charge_ticks)) <= 0 &&
        t.opponent_mode != P::MODE_BLOCK) {
        t.cursor = state.saved_command(DroneCursor::charged_action);  // a charged move
        goto newsc;
    }
    if (s32(r[A14] = fighter_target(c, me, TargetField::distance)) <= 200 && t.opponent_mode == P::MODE_BLOCK) {  // a blocker
        if (s32(r[A14] = fighter_target(c, me, TargetField::z)) > 40 ||
            s32(r[A14] = fighter_target(c, me, TargetField::x)) > 60) {
            t.cursor = A.drn_seekclose;
            goto newsc;
        }
        t.cursor = (r[A14] = rd_word(c, t.opponent + P::STICK_REL_CUR)) == G::MOVE_DOWN_LEFT ? A.m_shrtblkrdl : A.m_shrtblkr;
        goto getscrpt;
    }
    if (t.opponent_mode == P::MODE_DEAD) {
        t.cursor = A.drn_oppdead;
        goto newsc;
    }
slctscrpt: {
    const auto x = s32(fighter_target(c, me, TargetField::x));
    const auto z = s32(fighter_target(c, me, TargetField::z) * 2);
    const auto distance = std::max(x, z);
    const auto band = distance < 100 ? DroneDistance::short_range :
                      distance < 180 ? DroneDistance::middle_range : DroneDistance::long_range;
    r[A2] = t.own_mode;
    r[A3] = t.opponent_mode;
    const auto match = match_drone_modes(c, band, fighter_word(c, me, FighterWord::character), t.own_mode, t.opponent_mode);
    if (!match) return false;
    r[A0] = static_cast<uint32_t>(match->own);
    r[A14] = static_cast<uint32_t>(match->opponent);
    t.cursor = r[A1] = match->options;
}
getscrpt: {
    const auto options = read_drone_options(c, t.cursor);
    if (!options) return false;
    const auto last = options->last;
    auto last_choice = static_cast<uint32_t>(last);
    if (last < 0) last_choice = s32(t.skill16) > 26 * 16 ? 1 : 0u - last_choice;
    random_range(c, last_choice, depth);
    t.cursor = read_drone_choice(c, *options, r[A0]);
    if (c->stop) return false;
}
newsc:
    hit(p_script);
    state.set(DroneWord::script_mode, r[A0] = t.own_mode);
    if (t.own_mode == P::MODE_HEADHOLD) {  // holding: waits a while (more with buddies; at most 65, half the time)
        hit(p_hold_delay);
        r[A3] = s32(t.teammates) < 2 ? 1 : 22;
        random_range(c, read_drone_rule(c, DroneRule::hold, t.skill16 >> 4), depth);
        r[A3] += r[A0];
        if ((r[A0] = rd_word(c, A.pcnt) << 31) != 0 && s32(r[A3]) > 65) r[A3] = 65;
        r[A0] = 0;
        goto setbx;
    }
    if (t.own_mode == P::MODE_HEADHELD) {  // held: waits before reversing (at most 70, half the time)
        hit(p_held_delay);
        state.set(DroneWord::charge_buttons, r[A0] = 0);
        r[A3] = t.teammates;
        random_mask(c, 7, depth);
        if (r[A0] != 0) r[A3] = (r[A3] - 1) << 4;
        random_range(c, read_drone_rule(c, DroneRule::reversal, t.skill16 >> 4), depth);
        r[A3] += r[A0] + 1;
        r[A0] += 1;
        if ((r[A0] = rd_word(c, A.pcnt) << 31) != 0 && s32(r[A3]) > 70) r[A3] = 70;
        r[A0] = 0;
        goto setbx;
    }
cact:  // the script goes on - unless the mode changed
    if ((r[A0] = t.own_mode) != 0 && (r[A0] -= P::MODE_BLOCK) != 0) {
        r[A0] = state.word(DroneWord::script_mode);
        r[A1] = t.own_mode;
        if (r[A0] != r[A1]) goto dsabt;
    }
    for (;;) {  // the script's steps
        const auto step = read_drone_step(c, t.cursor);
        if (!step) return false;
        t.cursor = step->next;
        switch (step->action) {
        case DroneAction::input:
            r[A0] = step->first;
            r[A3] = step->second;
            goto setbx;
        case DroneAction::pause:
            r[A0] = step->first;
            goto dsdone;
        case DroneAction::seek:
            if (seek_opponent_impl(c, me, t.opponent, 70) != 0) {
                t.cursor = step->address;
                goto dsdone;
            }
            continue;
        case DroneAction::abort_by_skill:
            r[A0] = 0;
            if (t.opponent_mode == P::MODE_BLOCK) goto dsabt;
            r[A3] = step->first;
            random_range(c, 99, depth);
            r[A3] += t.skill16;
            r[A1] = read_drone_rule(c, DroneRule::repeat, t.skill16 >> 4, step->first);
            if (s32(r[A0]) < s32(r[A1])) continue;
            state.set(DroneWord::delay, r[A0] = 10);
            goto dsabt;
        case DroneAction::wait:
            if (!(((r[A0] = my(P::ANIMODE)) >> N::MODE_UNINT_BIT) & 1)) continue;
            t.cursor = step->address;
            goto dsdone;
        case DroneAction::abort_on_block:
            r[A0] = 0;
            if (t.opponent_mode != P::MODE_BLOCK) continue;
            goto dsabt;
        case DroneAction::charge:
            chrg(t);
            break;
        case DroneAction::check_run:
            chkrun(t);
            break;
        case DroneAction::call:
            if (step->first == S2.chrg) chrg(t);
            else if (step->first == S2.chkrun) chkrun(t);
            else if (!run_unbound_drone_action(c, step->first, DroneAction::call)) return false;
            break;
        case DroneAction::random_jump:
            random_range(c, 99, depth);
            r[A1] = step->first;
            r[A2] = step->second;
            if (s32(r[A0]) < s32(r[A1])) t.cursor = r[A2];
            break;
        case DroneAction::jump:
            r[A0] = 7;
            t.cursor = step->first;
            break;
        case DroneAction::code:
            hit(p_code);
            r[A0] = step->second - 7;
            if (!execute_script_code(t, step->first)) return false;
            break;
        }
    }
setbx:  // A0: buttons (low 5 bits) and stick (above, flipped when facing left); A3: ticks
    r[A1] = r[A0];
    r[A0] = (r[A0] << 27) >> 27;
    state.set(DroneWord::buttons, r[A0]);
    r[A1] >>= 5;
    if (!(((r[A14] = fighter_word(c, me, FighterWord::facing)) >> G::PLAYER_RIGHT_BIT) & 1)) {  // left and right swapped
        r[A0] = r[A1];
        r[A14] = r[A1];
        r[A1] <<= 30;
        r[A0] >>= 3;
        r[A14] = ((r[A14] << 29) >> 31) << 1;
        r[A1] |= r[A0];
        r[A1] |= r[A14];
        r[A1] = r[A1] << 2 | r[A1] >> 30;
    }
    state.set(DroneWord::stick, r[A1]);
    state.set(DroneWord::delay, r[A3]);
    if (s32(r[A3]) > 0) goto dsdone;
dsabt:
    hit(p_abort);
    t.cursor = 0;
dsdone:
    state.set_command(DroneCursor::action, t.cursor);
x:
    r[A0] = state.word(DroneWord::buttons);
butx:  // the buttons' and stick's changes
    r[A14] = state.word(DroneWord::charge_buttons);
    state.set(DroneWord::buttons, r[A0] |= r[A14]);
    t.buttons ^= r[A0];
    r[A1] = t.buttons;
    state.set(DroneWord::pressed_buttons, t.buttons &= r[A0]);
    state.set(DroneWord::released_buttons, r[A1] &= ~r[A0]);
    r[A0] = state.word(DroneWord::stick);
    t.stick ^= r[A0];
    r[A1] = t.stick;
    state.set(DroneWord::pressed_stick, t.stick &= r[A0]);
    state.set(DroneWord::released_stick, r[A1] &= ~r[A0]);
    r[A6] = t.buttons;  // the original's leftovers, as its callers find them
    r[A7] = t.stick;
    r[A9] = t.cursor;
    return !c->stop;
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}
template <void (*F)(gsp_t *)>
int leaf(gsp_t *c)
{
    F(c);
    return returns(c);
}
// A leaf that works in the tick's context: the native entry builds it from the registers and
// publishes the cursor back.
template <void (*F)(DroneTick &)>
int tick_leaf_entry(gsp_t *c)
{
    auto t = tick_from_registers(c);
    F(t);
    c->r[A9] = t.cursor;
    return returns(c);
}

// The reference's entrances: the machine arrives at the original's address, so the stack already holds
// the call's return word (depth 0) and the routines leave the registers the original's callers read.
int drone_main_entry(gsp_t *c)
{
    run(c, c->r[A13], 0);
    return c->stop ? 1 : returns(c);
}
int seek_entry(gsp_t *c)
{
    const auto stick = seek_opponent_impl(c, c->r[A13], c->r[A8], 70);
    c->r[A0] = stick;
    GSP_NZ(c, stick);
    c->v = 0;
    return returns(c);
}
int seek2_entry(gsp_t *c)
{
    const auto stick = seek_opponent_impl(c, c->r[A13], c->r[A8], c->r[A2]);
    c->r[A0] = stick;
    GSP_NZ(c, stick);
    c->v = 0;
    return returns(c);
}
int seekxz_entry(gsp_t *c)
{
    const auto x = c->r[A0], z = c->r[A1], range = c->r[A2], saved = c->r[A3];
    c->r[A14] = rd_word(c, c->r[A13] + P::OBJ_ZPOSINT) - z;  // the original's last read
    const auto stick = seek_stick_impl(c, c->r[A13], x, z, range);
    c->r[A0] = stick;
    c->r[A3] = saved;  // (B0 keeps it meanwhile, as the original)
    c->r[B0] = saved;
    GSP_NZ(c, stick);
    c->v = 0;
    return returns(c);
}
int seekdirdist_entry(gsp_t *c)
{
    return seek_direction_distance_impl(c, c->r[A13], c->r[A8], c->r[A7], 0) ? returns(c) : 1;
}
int calcskill_entry(gsp_t *c)
{
    if (!calculate_skill_impl(c, c->r[A13], 0)) return 1;
    c->r[A1] = A.atkcnt_t + 16 * (Dm::AT_NUM * G::NUM_WRES);
    c->r[B0] = 0;
    return returns(c);
}

}  // namespace

bool advance_drone_tick(gsp_t *c, uint32_t fighter, DroneDepth depth) { return run(c, fighter, depth); }

bool calculate_drone_skill(gsp_t *c, uint32_t fighter, DroneDepth depth)
{
    return calculate_skill_impl(c, fighter, depth);
}

uint32_t seek_stick(gsp_t *c, uint32_t fighter, uint32_t x, uint32_t z, uint32_t range)
{
    return seek_stick_impl(c, fighter, x, z, range);
}

uint32_t seek_opponent(gsp_t *c, uint32_t fighter, uint32_t opponent, uint32_t range)
{
    return seek_opponent_impl(c, fighter, opponent, range);
}

DronePlace drone_place_at(gsp_t *c, uint32_t opponent, uint32_t direction, uint32_t distance)
{
    return place_at_impl(c, opponent, direction, distance);
}

bool seek_direction_distance(gsp_t *c, uint32_t fighter, uint32_t opponent, uint32_t old_stick, DroneDepth depth)
{
    return seek_direction_distance_impl(c, fighter, opponent, old_stick, depth);
}

bool register_drone_ai(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_life_data(s);
    bind_drone_tables(s);
    bind_random(s);  // the draws it makes mix RAND with the stack (images.cpp)
    A = {s("process_ptrs"), s("PCNT"), s("CURRENT_LADDER"), s("LADDER"), s("round_tickcount"), s("atkcnt_t"),
         s("slhtoss"), s("drn_enterring"), s("drn_opinair"), s("drn_oprun"), s("drn_roll"), s("drn_inair"),
         s("drn_ontb"), s("drn_run"), s("drn_combo"), s("drn_seekclose"), s("drn_oppdead"), s("M_shrtblkr"),
         s("M_shrtblkrdl"), s("drone_main")};
    if (!error.empty()) return false;
    H = {s("__blk554#sine_t"), s("current_round"), s("PSTATUS"), s("p1winstreakd"), s("p1rounds"),
         s("drone_seek"), s("drone_seek2"), s("drone_seekxz"), s("drone_seekdirdist"), s("drone_calcskill"), s("RAND")};
    S2 = {s("DRONE::rnd"), s("DRONE::rndrng0"),
          s("drone_chrg"), s("drone_chkrun")};
    if (!error.empty()) return false;
    resume.yoko_charge = s("DRONE::__blk389.yok.resume");
    resume.bam_charge = s("DRONE::__blk389.bam.resume");
    resume.doink_charge = s("DRONE::__blk389.dnk2.resume");
    resume.run_charge = s("DRONE::__blk389.rx.resume");
    resume.seek_again = s("DRONE::__blk451.lp.resume");
    resume.seek_exit = s("DRONE::__blk451.x.resume");
    resume.seek_close_again = s("DRONE::__blk458.lp.resume");
    resume.seek_close_exit = s("DRONE::__blk458.x.resume");
    resume.retreat_again = s("DRONE::__blk465.lp.resume1");
    resume.retreat_exit = s("DRONE::__blk465.lp.resume2");
    resume.steer_run = s("DRONE::__blk475.rsk.resume");
    resume.run_attack = s("DRONE::__blk475.nchrg.resume");
    resume.abort_run = s("DRONE::__blk475.abrt.resume");
    resume.break_run = s("DRONE::__blk475.brkrun.resume");
    resume.enter_from_run = s("DRONE::__blk475.ering.resume");
    resume.seek_from_run = s("DRONE::__blk475.brkseek.resume");
    resume.ignore_runner = s("DRONE::__blk490.abrt.resume");
    resume.chase_runner = s("DRONE::__blk490.run.resume");
    resume.roll_again = s("DRONE::__blk496.lp.resume");
    resume.roll_exit = s("DRONE::__blk496.x.resume");
    resume.climb_again = s("DRONE::__blk504.lp.resume");
    resume.climb_exit = s("DRONE::__blk504.x.resume");
    resume.jump_down = s("DRONE::__blk504.jmp.resume");
    resume.climb_down = s("DRONE::__blk504.dn.resume");
    resume.climb_enter_ring = s("DRONE::__blk504.ering.resume");
    resume.airborne_again = s("DRONE::__blk517.lp.resume");
    resume.airborne_exit = s("DRONE::drn_inair.resume");
    resume.opponent_airborne_again = s("DRONE::__blk524.lp.resume");
    resume.opponent_airborne_exit = s("DRONE::__blk524.k.resume");
    resume.opponent_airborne_run = s("DRONE::__blk524.run.resume");
    resume.enter_again = s("DRONE::__blk533.lp.resume");
    resume.enter_buttons = s("DRONE::__blk533.sk.resume");
    resume.enter_exit = s("DRONE::__blk533.x.resume");
    resume.taunt_exit = s("DRONE::__blk541.x.resume");
    resume.approach_again = s("DRONE::__blk547.lp.resume");
    resume.approach_exit = s("DRONE::__blk547.x.resume");
    const ScriptCode bindings[] = {
        {s("DRONE::__blk389.yok.code"), drone_yok, tick_code_entry<drone_yok>, "#yok"},
        {s("DRONE::__blk389.bam.code"), drone_bam, tick_code_entry<drone_bam>, "#bam"},
        {s("DRONE::__blk389.dnk2.code"), drone_doink, tick_code_entry<drone_doink>, "#dnk2"},
        {s("DRONE::__blk389.run.code"), drone_run_charge, tick_code_entry<drone_run_charge>, "#run"},
        {s("DRONE::drn_combo.code"), drone_combo, tick_code_entry<drone_combo>, "drn_combo"},
        {s("DRONE::drn_seek.code"), drone_seek, tick_code_entry<drone_seek>, "drn_seek"},
        {s("DRONE::drn_seekclose.code"), drone_seek_close, tick_code_entry<drone_seek_close>, "drn_seekclose"},
        {s("DRONE::drn_retreat.code"), drone_retreat, tick_code_entry<drone_retreat>, "drn_retreat"},
        {s("DRONE::__blk465.lp.code"), drone_retreat_stop, tick_code_entry<drone_retreat_stop>, "drn_retreat 2"},
        {s("DRONE::drn_run.code"), drone_drn_run, tick_code_entry<drone_drn_run>, "drn_run"},
        {s("DRONE::drn_oprun.code"), drone_oprun, tick_code_entry<drone_oprun>, "drn_oprun"},
        {s("DRONE::drn_roll.code"), drone_roll, tick_code_entry<drone_roll>, "drn_roll"},
        {s("DRONE::__blk496.lp.code"), drone_roll_strt, tick_code_entry<drone_roll_strt>, "drn_roll 2"},
        {s("DRONE::drn_climbtb.code"), drone_climbtb, tick_code_entry<drone_climbtb>, "drn_climbtb"},
        {s("DRONE::drn_ontb.code"), drone_ontb, tick_code_entry<drone_ontb>, "drn_ontb"},
        {s("DRONE::drn_inair.code"), drone_inair, tick_code_entry<drone_inair>, "drn_inair"},
        {s("DRONE::drn_opinair.code"), drone_opinair, tick_code_entry<drone_opinair>, "drn_opinair"},
        {s("DRONE::__blk524.lp.code"), drone_opinair_close, tick_code_entry<drone_opinair_close>, "drn_opinair 2"},
        {s("DRONE::drn_enterring.code"), drone_enterring, tick_code_entry<drone_enterring>, "drn_enterring"},
        {s("DRONE::drn_taunt.code"), drone_taunt, tick_code_entry<drone_taunt>, "drn_taunt"},
        {s("DRONE::drn_oppdead.code"), drone_oppdead, tick_code_entry<drone_oppdead>, "drn_oppdead"},
        {s("DRONE::__blk547.lp.code"), drone_oppdead_close, tick_code_entry<drone_oppdead_close>, "drn_oppdead 2"},    };
    static_assert(std::size(bindings) == std::tuple_size_v<decltype(script_code)>);
    std::copy(std::begin(bindings), std::end(bindings), script_code.begin());
    if (!error.empty()) return false;
    for (const auto &site : bindings)
        if (!register_native(site.address, 1, site.original, site.name)) {
            error = std::string("cannot register the drone script code ") + site.name;
            return false;
        }
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : {std::tuple{A.entry, &drone_main_entry, "drone_main (C++)"},
                                         std::tuple{H.seek, &seek_entry, "drone_seek (C++)"},
                                         std::tuple{H.seek2, &seek2_entry, "drone_seek2 (C++)"},
                                         std::tuple{H.seekxz, &seekxz_entry, "drone_seekxz (C++)"},
                                         std::tuple{H.seekdirdist, &seekdirdist_entry, "drone_seekdirdist (C++)"},
                                         std::tuple{H.calcskill, &calcskill_entry, "drone_calcskill (C++)"},
                                         std::tuple{S2.rnd, &leaf<rnd_leaf>, "rnd (DRONE, C++)"},
                                         std::tuple{S2.rndrng0, &leaf<rndrng0_leaf>, "rndrng0 (DRONE, C++)"},
                                         std::tuple{S2.chrg, &tick_leaf_entry<chrg>, "drone_chrg (C++)"},
                                         std::tuple{S2.chkrun, &tick_leaf_entry<chkrun>, "drone_chkrun (C++)"}})
        if (!register_native(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}

}  // namespace wwf::game
