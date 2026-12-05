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
#include "game/drone_script.h"
#include "game/drone_state.h"
#include "game/drone_tables.h"
#include "game/integer_math.h"
#include "game/cmos.h"
#include "game/lifebar.h"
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

// The stick toward a place (A0 x, A1 z) until within A2 of it on each axis (drone_seekxz): DRN_JOY, also in A0
// (Z/N as MOVE A0,A0: 0 when there). drone_seek2: the opponent's place; drone_seek: within 70 of him. B0 meanwhile
// holds A3, as the original.
void seekxz(gsp_t *c)
{
    uint32_t *r = c->r;
    r[B0] = r[A3];
    r[A3] = rd_word(c, r[A13] + P::OBJ_XPOSINT) - r[A0];
    r[A0] = 0;
    r[A14] = r[A3];
    r[A3] = (s32(r[A3]) < 0 ? 0u - r[A3] : r[A3]) - r[A2];
    if (s32(r[A3]) > 0) r[A0] = s32(r[A14]) < 0 ? G::MOVE_RIGHT : G::MOVE_LEFT;
    r[A3] = rd_word(c, r[A13] + P::OBJ_ZPOSINT) - r[A1];
    r[A14] = r[A3];
    r[A3] = (s32(r[A3]) < 0 ? 0u - r[A3] : r[A3]) - r[A2];
    if (s32(r[A3]) > 0) r[A0] += s32(r[A14]) < 0 ? G::MOVE_DOWN : G::MOVE_UP;
    drone_state(c, r[A13]).set(DroneWord::stick, r[A0]);
    r[A3] = r[B0];
    c->z = r[A0] == 0;
    c->n = s32(r[A0]) < 0;
    c->v = 0;
}
void seek2(gsp_t *c)
{
    c->r[A0] = rd_word(c, c->r[A8] + P::OBJ_XPOSINT);
    c->r[A1] = rd_word(c, c->r[A8] + P::OBJ_ZPOSINT);
    seekxz(c);
}
void seek(gsp_t *c)
{
    c->r[A2] = 70;
    seek2(c);
}

// The place at direction A2 (0-15, around the opponent) and distance A3 (x20 steps) from the opponent - in A0 (x),
// A1 (z) - if it lies inside the ring's middle (x within 220 of its centre, z between the ropes); A2 0 if not (Z).
bool place_ok(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A2] = ((r[A2] + r[A3]) << 4) + H.sine_t;
    r[A14] = rd_word(c, r[A2] + 64);
    r[A0] = rd_word(c, r[A8] + P::OBJ_XPOSINT) + r[A14];
    bool ok = s32(r[A0]) >= s32(R::RING_X_CENTER - 220) && s32(r[A0]) <= s32(R::RING_X_CENTER + 220);
    if (ok) {
        r[A14] = rd_word(c, r[A2]);
        r[A1] = rd_word(c, r[A8] + P::OBJ_ZPOSINT) + r[A14];
        ok = s32(r[A1]) >= s32(R::RING_TOP) && s32(r[A1]) <= s32(R::RING_BOT);
    }
    if (!ok) r[A2] = 0;
    return r[A2] != 0;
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
    r[A1] += r[SP];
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

void random_mask(gsp_t *c, uint32_t mask)
{
    const Frame frame(c);
    c->r[A0] = mask;
    rnd_leaf(c);
}

void random_range(gsp_t *c, uint32_t limit)
{
    const Frame frame(c);
    c->r[A0] = limit;
    rndrng0_leaf(c);
}

// Hanging back: toward the place at the drone's direction and distance from the opponent (DRN_SEEKDIR, _SEEKDIST);
// one outside the ring: the nearest direction either way that isn't (none: the stick let go). There, a passive drone
// drifts round him (the direction a random step or two either way).
bool seekdirdist(gsp_t *c)
{
    uint32_t *r = c->r;
    const auto state = drone_state(c, r[A13]);
    r[A4] = state.word(DroneWord::seek_direction);
    r[A3] = state.word(DroneWord::seek_distance);
    r[A0] = r[A3];
    r[A3] = (r[A3] << 4) + (r[A0] << 2);  // x20
    r[A2] = r[A4];
    if (!place_ok(c)) {
        bool found = false;
        r[A5] = r[A4];
        for (r[B0] = 7; r[B0] != 0; r[B0]--) {
            r[A4] = (r[A4] + 1) & 15;
            r[A2] = r[A4];
            if (place_ok(c)) {
                found = true;
                break;
            }
            r[A5] = (r[A5] - 1) & 15;
            r[A2] = r[A5];
            if (place_ok(c)) {
                r[A4] = r[A5];
                found = true;
                break;
            }
        }
        if (!found) {
            hit(p_seek_none);
            state.set(DroneWord::stick, r[A0] = 0);
            return true;
        }
        state.set(DroneWord::seek_direction, r[A4]);
    }
    r[A2] = 30;
    {
        const Frame f(c);  // CALLR drone_seekxz
        seekxz(c);
    }
    if (!c->z) return true;
    if (s32(r[A0] = state.word(DroneWord::behavior) + 1) >= 0) return true;  // -1: stays
    hit(p_seek_drift);
    state.set(DroneWord::stick, r[A7]);
    random_mask(c, 3);
    if (--r[A0] == 0) r[A0] -= 2;
    if (s32(++r[A0]) <= 0) r[A0] -= 2;
    r[A4] = (r[A4] + r[A0]) & 15;
    state.set(DroneWord::seek_direction, r[A4]);
    return true;
}

// The drone's skill for the round (DRN_SKILL 0-29): by the ladder's position, a random -2..2 (drawn in the round's
// first), the human side's matches won (lost) and rounds won, the round, the operator's difficulty. The block
// counts start again.
bool calcskill(gsp_t *c)
{
    constexpr uint32_t kAdjDiff = eq::audit::ADJDIFF;
    uint32_t *r = c->r;
    r[A0] = fighter_word(c, r[A13], FighterWord::control_type);
    set_result_flags(c,r[A0]);
    if (!r[A0]) return true;  // a human
    hit(p_skill);
    r[A0] = drone_state(c, r[A13]).word(DroneWord::skill_variation);
    r[A3] = rd_word(c, H.current_round) - 1;
    if (s32(r[A3]) <= 0) {
        random_range(c, 4);
        drone_state(c, r[A13]).set(DroneWord::skill_variation, r[A0] -= 2);
    }
    r[A5] = static_cast<uint32_t>(s32(rd_long(c, A.current_ladder) - A.ladder) >> 5);
    r[A1] = static_cast<uint32_t>(s32(r[A5]) >> 1);
    r[A5] += r[A1] + r[A0];
    r[A4] = (rd_word(c, H.pstatus) & 1) ? 0 : 16;
    r[A0] = rd_word(c, H.p1winstreakd + r[A4]);
    if (s32(r[A0]) >= 0) r[A5] += r[A0] <<= 1;
    r[A5] += r[A0] <<= 1;
    r[A0] = rd_word(c, H.p1rounds + r[A4]);
    r[A5] += r[A0];
    r[A5] += r[A0] <<= 1;
    r[A5] -= r[A3] <<= 1;
    if (!call_cpp<read_adjustment>(c, {{A0, kAdjDiff}})) return false;
    r[A0] = (r[A0] - 2) << 1;
    if (s32(r[A5] += r[A0]) < 0) r[A5] = 0;
    gsp_sub(c,r[A5],29,0);
    if (!(c->n ^ c->v) && !c->z) r[A5] = 29;
    drone_state(c, r[A13]).set(DroneWord::skill, r[A5]);
    r[A0] = 0;
    r[A1] = A.atkcnt_t;
    set_result_flags(c,Dm::AT_NUM * G::NUM_WRES);
    for (r[B0] = Dm::AT_NUM * G::NUM_WRES; r[B0] != 0; r[B0]--, r[A1] += 16) wr_word(c, r[A1], 0);
    return true;
}

// ---- drone_chrg: a charge move (two per wrestler, one at random) unless one is charging ----------------------------
void chrg(gsp_t *c)
{
    uint32_t *r = c->r;
    const auto state = drone_state(c, r[A13]);
    if ((r[A14] = state.word(DroneWord::charge_buttons)) != 0) return;
    hit(p_chrg);
    r[A0] = 0x20;
    {
        const Frame f(c);  // CALLR rnd
        rnd_leaf(c);
    }
    const auto charge = read_drone_charge(c, fighter_word(c, r[A13], FighterWord::character), r[A0] >> 5);
    if (!charge) return;
    state.set(DroneWord::charge_buttons, r[A0] = static_cast<uint32_t>(charge->buttons));
    state.set(DroneWord::charge_ticks, r[A0] = static_cast<uint32_t>(charge->delay));
    r[A1] = charge->source + 32;
    state.set_command(DroneCursor::charged_action, r[A1]);
}

// ---- drone_chkrun (DS_CALL): A9 past the script's run buttons if running would be bad here -------------------------
void chkrun(gsp_t *c)
{
    uint32_t *r = c->r;
    const auto my = [&](uint32_t f) { return rd_word(c, r[A13] + f); };
    r[A0] = my(P::OBJ_XPOSINT);
    r[A1] = my(P::OBJ_ZPOSINT);
    r[A2] = fighter_word(c, r[A13], FighterWord::facing);
    const int32_t x = s32(r[A0]);
    bool bad;
    if ((r[A14] = fighter_word(c, r[A13], FighterWord::ring_level)) == 0) {  // in the ring: not at one down, nor one near in z but far in x
        bad = r[B0 + 7] != P::MODE_ONGROUND && s32(r[A1] = fighter_target(c, r[A13], TargetField::z)) < 70 &&
              s32(r[A1] -= 30) > 0 && s32(r[A0] = fighter_target(c, r[A13], TargetField::x)) < 150;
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
        r[A9] += 32;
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

// A call of a helper from the code (CALLR: a frame), its result's Z.
bool helper(gsp_t *c, void (*f)(gsp_t *))
{
    const Frame fr(c);
    f(c);
    return c->z;
}
bool helper(gsp_t *c, bool (*f)(gsp_t *))
{
    const Frame fr(c);
    return f(c);
}
uint32_t my(gsp_t *c, uint32_t f) { return rd_word(c, c->r[A13] + f); }
uint32_t his(gsp_t *c, uint32_t f) { return rd_word(c, c->r[A8] + f); }
uint32_t absd(uint32_t a, uint32_t b) { return s32(a - b) < 0 ? b - a : a - b; }

// drone_chrg's scripts: #yok aggressive; #bam / #dnk2 fire the charge; #run fires it when close.
uint32_t cd_yok(gsp_t *c)
{
    drone_state(c, c->r[A13]).set(DroneWord::behavior, c->r[A0] = 1);
    return resume.yoko_charge;
}
uint32_t cd_fire(gsp_t *c, uint32_t next_word)
{
    hit(p_cd_fire);
    drone_state(c, c->r[A13]).set(DroneWord::charge_buttons, c->r[A0] = 0);
    return next_word;
}
uint32_t cd_bam(gsp_t *c) { return cd_fire(c, resume.bam_charge); }
uint32_t cd_doink(gsp_t *c) { return cd_fire(c, resume.doink_charge); }
uint32_t cd_run(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A14] = his(c, P::OBJ_XPOSINT);
    if (s32(r[A0] = absd(my(c, P::OBJ_XPOSINT), r[A14])) < 150) {
        r[A14] = his(c, P::OBJ_ZPOSINT);
        if (s32(r[A1] = absd(my(c, P::OBJ_ZPOSINT), r[A14])) < 40) {
            hit(p_cd_run_fire);
            drone_state(c, r[A13]).set(DroneWord::charge_buttons, r[A0] = 0);
        }
    }
    return resume.run_charge;
}
// drn_combo: switch to the wrestler's combo script.
uint32_t cd_combo(gsp_t *c)
{
    uint32_t *r = c->r;
    const auto script = read_drone_character_script(c, DroneFighterScript::combo,
                                                    fighter_word(c, r[A13], FighterWord::character));
    r[A0] = script.source;
    return script.script;
}
// drn_seek / drn_seekclose: to him (beside him, 32 off), a tick at a time - not in another mode, 1 in 64 gives up.
bool may_seek(gsp_t *c)
{
    uint32_t *r = c->r;
    if ((r[A0] = r[B0 + 6]) != 0 && (r[A0] -= P::MODE_BLOCK) != 0) return false;
    r[A0] = 0x3F;
    return !helper(c, rnd_leaf);
}
uint32_t cd_seek(gsp_t *c)
{
    if (may_seek(c) && !helper(c, seek)) return resume.seek_again;
    return resume.seek_exit;
}
uint32_t cd_seekclose(gsp_t *c)
{
    uint32_t *r = c->r;
    if (may_seek(c)) {
        r[A14] = my(c, P::OBJ_XPOSINT);
        r[A2] = 32;
        r[A0] = his(c, P::OBJ_XPOSINT);
        if (s32(r[A14]) < s32(r[A0])) r[A2] = 0u - r[A2];
        r[A0] += r[A2];
        r[A1] = his(c, P::OBJ_ZPOSINT);
        r[A2] = 23;
        if (!helper(c, seekxz)) return resume.seek_close_again;
    }
    return resume.seek_close_exit;
}
// drn_retreat: far off, a tick at a time; 1 in 32 to stop.
uint32_t retreat_lp(gsp_t *c)
{
    if (!helper(c, seekdirdist)) return 0;
    return resume.retreat_again;
}
uint32_t cd_retreat(gsp_t *c)
{
    drone_state(c, c->r[A13]).set(DroneWord::seek_distance, c->r[A0] = 4);
    return retreat_lp(c);
}
uint32_t cd_retreat2(gsp_t *c)
{
    c->r[A0] = 0x1F;
    if (!helper(c, rnd_leaf)) return retreat_lp(c);
    return resume.retreat_exit;
}
// drn_run: running - steer at him (#rsk), break off (#brkrun), go round to the ring (#ering, #brkseek) or attack.
uint32_t cd_run_rsk(gsp_t *c)
{
    uint32_t *r = c->r;
    hit(p_cd_steer);
    r[A2] = 10;
    helper(c, seek2);
    drone_state(c, r[A13]).set(DroneWord::stick, r[A0] &= ~(G::MOVE_LEFT | G::MOVE_RIGHT));
    return resume.steer_run;
}
uint32_t cd_drn_run(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t b7 = r[B0 + 7];
    if ((r[A0] = r[B0 + 6] - P::MODE_RUNNING) != 0 && (r[A0] -= P::MODE_BOUNCING - P::MODE_RUNNING) != 0)
        return resume.abort_run;
    r[A0] = 0x1FF;
    if (helper(c, rnd_leaf)) return resume.break_run;
    r[A4] = my(c, P::OBJ_XVEL + 16) << 3;  // where we both will be
    r[A1] = his(c, P::OBJ_XVEL + 16) << 5;
    r[A0] = his(c, P::OBJ_XPOSINT) + r[A1];
    r[A1] = my(c, P::OBJ_XPOSINT) + r[A4];
    r[A3] = r[A1];
    r[A0] -= r[A1];
    r[A1] = r[A4] ^ r[A0];  // negative: running away from him
    r[A0] = s32(r[A0]) < 0 ? 0u - r[A0] : r[A0];
    r[A2] = fighter_target(c, c->r[A13], TargetField::z);
    bool cont = false;
    if ((r[A14] = fighter_word(c, c->r[A13], FighterWord::ring_level)) != 0) {  // outside
        if (s32(r[A0]) > 300) return resume.enter_from_run;
        if (s32(r[A1]) < 0) return resume.break_run;
        if (s32(r[A2] -= 30) > 0) return resume.seek_from_run;
        cont = true;
    } else {
        const bool rope = s32(r[A4]) < 0 ? s32(r[A3]) <= s32(R::RING_X_CENTER - 210)
                                         : s32(r[A3]) >= s32(R::RING_X_CENTER + 210);
        if (rope && s32(r[A14] = fighter_word(c, c->r[A8], FighterWord::getup_time)) <= 0 && b7 != P::MODE_ONGROUND && s32(r[A0]) <= 300 &&
            (b7 == P::MODE_RUNNING || s32(r[A0]) <= 180) && s32(r[A2]) < 90)
            return resume.break_run;  // into the ropes with him near: break off
        if (s32(r[A1]) < 0) return cd_run_rsk(c);
    }
    (void)cont;
    if (b7 == P::MODE_INAIR2) return resume.break_run;
    if (s32(r[A2] -= 30) > 0 || s32(r[A0]) > 250) return cd_run_rsk(c);
    r[A2] = r[A0];
    r[A0] = 120;
    helper(c, rndrng0_leaf);
    if (s32(r[A2]) > s32(r[A0] += 130)) return cd_run_rsk(c);
    r[A0] = b7 - P::MODE_PUPPET2;
    if (r[A0] == 0 || (r[A0] -= P::MODE_PUPPET - P::MODE_PUPPET2) == 0 || b7 == P::MODE_HEADHELD ||
        b7 == P::MODE_HEADHOLD || b7 == P::MODE_ATTACHED)
        return resume.break_run;
    const auto state = drone_state(c, r[A13]);
    if ((r[A0] = state.word(DroneWord::charge_buttons)) != 0 && s32(r[A0] = state.word(DroneWord::charge_ticks)) <= 0) {
        hit(p_cd_fire);
        state.set(DroneWord::charge_buttons, r[A0] = 0);
        return resume.abort_run;
    }
    hit(p_cd_run_attack);
    return resume.run_attack;  // an attack from the run
}
// drn_oprun: he runs at us - run at him too (unless 7 in 8, or he isn't coming in a line).
uint32_t cd_oprun(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A0] = 7;
    if (helper(c, rnd_leaf)) {
        r[A0] = his(c, P::OBJ_XPOSINT) - my(c, P::OBJ_XPOSINT);
        r[A1] = his(c, P::OBJ_XVEL + 16) ^ r[A0];
        r[A0] = s32(r[A0]) < 0 ? 0u - r[A0] : r[A0];
        r[A2] = fighter_target(c, c->r[A13], TargetField::z);
        if (s32(r[A2]) <= s32(r[A0]) && (s32(r[A1]) < 0 || s32(r[A14] = fighter_word(c, c->r[A8], FighterWord::getup_time)) > 0)) {
            hit(p_cd_oprun);
            return resume.chase_runner;
        }
    }
    return resume.ignore_runner;
}
// drn_roll: on the ground with him near - roll away from him, 1 in 128 to stop; then block while standing.
uint32_t cd_roll_strt(gsp_t *c)
{
    uint32_t *r = c->r;
    if (r[B0 + 6] == P::MODE_ONGROUND && s32(r[A0] = fighter_target(c, c->r[A13], TargetField::x)) <= 150 &&
        s32(r[A0] = fighter_target(c, c->r[A13], TargetField::z)) <= 70) {
        r[A2] = 0;
        if (!helper(c, seek2)) {
            hit(p_cd_roll);
            r[A1] = 3;
            drone_state(c, r[A13]).set(DroneWord::stick, r[A0] ^= r[A1]);  // up and down swapped: away
            r[A0] = 0x7F;
            if (!helper(c, rnd_leaf)) return resume.roll_again;
        }
    }
    return resume.roll_exit;
}
uint32_t cd_roll(gsp_t *c)
{
    helper(c, chrg);
    return cd_roll_strt(c);
}
// drn_climbtb / drn_ontb: to the near turnbuckle (pushed into it), climb, jump or get down; out: enter the ring.
uint32_t cd_climbtb(gsp_t *c)
{
    uint32_t *r = c->r;
    if (s32(r[A0] = r[B0 + 3] - 1) > 0) {
        r[A0] = 1;
        if (!helper(c, rnd_leaf)) return resume.climb_exit;
    }
    return resume.climb_again;
}
uint32_t cd_ontb(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A2] = r[B0 + 7];
    if (r[B0 + 6] == P::MODE_ONTURNBKL) {
        if ((r[A2] -= P::MODE_ONTURNBKL) == 0) return resume.climb_down;  // he's up too: down
        r[A6] = 0;  // jump (the button's press seen)
        return resume.jump_down;
    }
    if ((r[A0] = fighter_word(c, c->r[A13], FighterWord::ring_level)) != 0) return resume.climb_enter_ring;
    if ((r[A0] = fighter_word(c, c->r[A13], FighterWord::character) - 3) == 0 && (r[A0] = fighter_word(c, c->r[A8], FighterWord::ring_level)) != 0)
        return resume.climb_exit;  // Yokozuna: not at one outside
    if ((r[A2] -= P::MODE_ONTURNBKL) == 0 || (r[A2] -= P::MODE_INAIR2 - P::MODE_ONTURNBKL) == 0)
        return resume.climb_exit;
    hit(p_cd_ontb);
    r[A0] = s32(my(c, P::OBJ_XPOSINT)) > s32(R::RING_X_CENTER) ? R::RING_X_CENTER + 225 : R::RING_X_CENTER - 225;
    r[A1] = my(c, P::OBJ_XPOSINT);
    r[A3] = r[A0];
    r[A1] = R::RING_TOP;
    r[A2] = 32;
    if (helper(c, seekxz)) {  // there: push into it
        r[A0] = r[A3];
        r[A1] = R::RING_TOP - 10;
        r[A2] = 0;
        helper(c, seekxz);
    }
    if (s32(r[A0] = fighter_target(c, c->r[A13], TargetField::x)) > 120 || s32(r[A0] = fighter_target(c, c->r[A13], TargetField::z)) > 70)
        return resume.climb_again;
    return resume.climb_exit;
}
// drn_inair: in the air: steer at him.
uint32_t cd_inair(gsp_t *c)
{
    c->r[A2] = 0;
    helper(c, seek2);
    if (c->r[B0 + 6] == P::MODE_INAIR2) return resume.airborne_again;
    return resume.airborne_exit;
}
// drn_opinair: he is in the air - run away (half the time), or wait till he comes down near and jump up.
uint32_t opinair_lp(gsp_t *c)
{
    if (c->r[B0 + 7] != P::MODE_INAIR2) return resume.opponent_airborne_exit;
    return resume.opponent_airborne_again;
}
uint32_t cd_opinair(gsp_t *c)
{
    c->r[A0] = 1;
    if (!helper(c, rnd_leaf)) return resume.opponent_airborne_run;
    return opinair_lp(c);
}
uint32_t cd_opinair2(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A1] = fighter_target(c, c->r[A13], TargetField::x);
    r[A14] = fighter_target(c, c->r[A13], TargetField::z);
    if (s32(r[A14]) < s32(r[A1])) r[A14] = r[A1];
    if (s32(r[A14]) > 150) return opinair_lp(c);
    return resume.opponent_airborne_exit;
}
// drn_enterring: outside with him in: to the nearest way in (the side, or the top / bottom edge), then all buttons.
uint32_t cd_enterring(gsp_t *c)
{
    uint32_t *r = c->r;
    if ((r[A0] = fighter_word(c, c->r[A8], FighterWord::ring_level)) != 0 || (r[A0] = fighter_word(c, c->r[A13], FighterWord::ring_level)) == 0) return resume.enter_exit;
    r[A14] = my(c, P::OBJ_XPOSINT);
    r[A1] = R::RING_Z_CENTER;
    r[A0] = R::RING_X_CENTER - 260;
    if (s32(r[A14]) > s32(r[A0]) && (r[A0] = R::RING_X_CENTER + 260, s32(r[A14]) < s32(r[A0]))) {
        r[A14] = my(c, P::OBJ_ZPOSINT);
        r[A0] = R::RING_X_CENTER;
        r[A1] = R::RING_TOP - 10;
        if (s32(r[A14]) > s32(r[A1])) r[A1] = R::RING_BOT + 10;
    }
    r[A2] = 10;
    if (!helper(c, seekxz)) return resume.enter_again;
    hit(p_cd_enter);
    return resume.enter_buttons;
}
// drn_taunt: with him far (z 100+, x within 300): a taunt - its risk bonus for 6 s.
uint32_t cd_taunt(gsp_t *c)
{
    uint32_t *r = c->r;
    if (s32(r[A0] = his(c, P::OBJ_ZPOSINT) - my(c, P::OBJ_ZPOSINT)) >= 100 &&
        s32(r[A0] = absd(his(c, P::OBJ_XPOSINT), my(c, P::OBJ_XPOSINT))) <= 300) {
        hit(p_cd_taunt);
        wr_word(c, r[A13] + P::RISK, r[A0] = 0x8000 + 6 * 60);
        r[A0] = read_drone_character_script(c, DroneFighterScript::taunt,
                                            fighter_word(c, r[A13], FighterWord::character)).script;
        const Frame f(c);  // CALLA change_anim1a
        if (!change_anim1a(c)) return 0;
    }
    return resume.taunt_exit;
}
// drn_oppdead: walk up to the dead one (the Undertaker closer: 32, else 90; through him), then punch.
uint32_t oppdead_lp(gsp_t *c)
{
    drone_state(c, c->r[A13]).set(DroneWord::seek_direction, c->r[A0] = 0);
    drone_state(c, c->r[A13]).set(DroneWord::seek_distance, 0);
    if (!helper(c, seekdirdist)) return 0;
    return resume.approach_again;
}
uint32_t cd_oppdead(gsp_t *c) { return oppdead_lp(c); }
uint32_t cd_oppdead2(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A1] = 32;
    if ((r[A0] = fighter_word(c, c->r[A13], FighterWord::character) - 2) != 0) r[A1] = 90;
    if (s32(r[A0] = fighter_target(c, c->r[A13], TargetField::distance)) > s32(r[A1])) {
        fighter_track(c, r[A8], FighterTrack::main).write(TrackWord::mode, r[A0] = his(c, P::ANIMODE) | N::MODE_OVERLAP);
        if ((r[A0] = drone_state(c, c->r[A13]).word(DroneWord::stick)) != 0) return oppdead_lp(c);
    }
    return resume.approach_exit;
}

using DroneCode = uint32_t (*)(gsp_t *);

// Keep EXGPC's calling convention at the original's entry points.
template<DroneCode Action>
int legacy_code_entry(gsp_t *c)
{
    const auto back = c->r[A9];
    const auto next = Action(c);
    if (next) {
        if constexpr (Action == cd_combo) c->r[A1] = back;
        c->r[A9] = next;
        c->pc = back;
    }
    return 1;
}

struct ScriptCode {
    uint32_t address;
    DroneCode handler;
    gsp_native_fn original;
    const char *name;
};
std::array<ScriptCode, 22> script_code;

bool execute_script_code(gsp_t *c, uint32_t address)
{
    for (const auto &site : script_code) {
        if (address == site.address) {
            const auto next = site.handler(c);
            if (c->stop || !next) return false;
            c->r[A9] = next;
            return true;
        }
    }
    c->r[A9] = kGspBack;
    return run_unbound_drone_action(c, address, DroneAction::code);
}

bool run(gsp_t *c)
{
    uint32_t *r = c->r;
    uint32_t &b0 = r[B0], &b2 = r[B0 + 2], &b3 = r[B0 + 3], &b6 = r[B0 + 6], &b7 = r[B0 + 7];
    const uint32_t me = r[A13];
    const auto state = drone_state(c, me);
    const auto my = [&](uint32_t f) { return rd_word(c, me + f); };
    const auto opp = [&](uint32_t f) { return rd_word(c, r[A8] + f); };
    hit(p_tick);

    r[A6] = state.word(DroneWord::buttons);
    r[A7] = state.word(DroneWord::stick);
    r[A14] = A.process_ptrs + 32 * fighter_target(c, me, TargetField::slot);
    r[A8] = wrestler_at_slot(c, r[A14]);
    r[A10] = state.word(DroneWord::skill) << 4;
    b6 = r[A0] = fighter_word(c, me, FighterWord::mode);
    b7 = r[A0] = fighter_word(c, r[A8], FighterWord::mode);

    // the team: how many alive (B3), how many of them nearer the same opponent (B2)
    r[A2] = A.process_ptrs;
    b2 = b3 = 0;
    for (b0 = G::NUM_WRES; b0 != 0; b0--) {
        r[A3] = wrestler_at_slot(c, r[A2]);
        r[A2] += 32;
        if (!r[A3]) continue;
        r[A0] = fighter_word(c, me, FighterWord::team);
        if ((r[A1] = fighter_word(c, r[A3], FighterWord::team)) != r[A0]) continue;
        if ((r[A0] = fighter_word(c, r[A3], FighterWord::mode) - P::MODE_DEAD) == 0) continue;
        b3++;
        r[A0] = fighter_target(c, me, TargetField::slot);
        if ((r[A1] = fighter_target(c, r[A3], TargetField::slot)) != r[A0]) continue;
        r[A0] = fighter_target(c, me, TargetField::distance);
        r[A1] = fighter_target(c, r[A3], TargetField::distance);
        if (s32(r[A0]) > s32(r[A1])) b2++;
    }
    if (b2 != 0) {  // not the nearest: hang back (-3)
        if ((r[A9] = state.saved_command(DroneCursor::action)) != 0) goto ffx;
        r[A0] = state.word(DroneWord::behavior);
        state.set(DroneWord::behavior, r[A1] = static_cast<uint32_t>(-3));
        if ((r[A0] += 3) != 0) goto newmdm3;
        goto ffx;
    }
    if ((r[A0] = state.word(DroneWord::behavior) + 3) == 0) goto newmd;
ffx:  // a new mode now and then
    if ((r[A0] = rd_word(c, A.pcnt) << 27) != 0) goto nomdchk;
    random_mask(c, 3);
    if (!c->z) goto nomdchk;
    if (s32(r[A0] = state.word(DroneWord::behavior) + 3) <= 0) goto newmdm3;
newmd:
    hit(p_mode);
    r[A0] = 1;
    r[A1] = rd_long(c, A.current_ladder);
    if (r[A1] != A.ladder) {  // not the first match of the ladder: more aggressive with skill
        r[A0] = 3;
        if (s32(r[A10]) > 13 * 16) r[A0]++;
    }
    random_range(c, r[A0]);
    state.set(DroneWord::behavior, r[A0] -= 2);  // -2 to 2
    if ((r[A9] = state.saved_command(DroneCursor::action)) == 0) state.set(DroneWord::stick, r[A0] = 0);
newmdm3:  // which side of the opponent, how far
    r[A2] = 4;
    r[A0] = my(P::OBJ_XPOSINT);
    r[A1] = opp(P::OBJ_XPOSINT);
    if (s32(r[A0] -= r[A1]) < 0) r[A2] = 12;
    state.set(DroneWord::seek_direction, r[A2]);
    random_range(c, 4);
    if ((r[A1] = state.word(DroneWord::behavior) + 3) == 0) {  // hanging back: 3-4 or 4-5, further by the ranking
        r[A0] = (r[A0] & 1) + 2;
        r[A14] = b2;
        r[A0] += r[A14];
    }
    state.set(DroneWord::seek_distance, r[A0]);
nomdchk:  // passive: keeps its distance
    if (s32(r[A0] = state.word(DroneWord::behavior)) < 0 && b6 == 0 && (r[A9] = state.saved_command(DroneCursor::action)) == 0)
        if (!helper(c, seekdirdist)) return false;
    if ((r[A0] = state.word(DroneWord::charge_buttons)) != 0) state.set(DroneWord::charge_ticks, r[A0] = state.word(DroneWord::charge_ticks) - 1);
    // down: gets up sooner, by skill
    if (s32(r[A2] = fighter_word(c, me, FighterWord::getup_time)) > 0) {
        random_range(c, 99);
        r[A1] = read_drone_rule(c, DroneRule::getup, r[A10] >> 4);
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
    r[A4] = fighter_word(c, r[A8], FighterWord::attack_time);
    r[A5] = rd_word(c, A.round_tickcount);
    if (s32(r[A4] -= r[A5]) < 0) goto noblk;
    r[A1] = 50;
    r[A2] = fighter_word(c, r[A8], FighterWord::attack_type);
    if (r[A2] == Dm::AT_PUSH) goto noblk;
    if (r[A2] != Dm::AT_MSL) {
        if (s32(r[A0] = fighter_target(c, me, TargetField::x)) > 180) goto noblk;
        r[A1] = 100;
    }
    if (s32(r[A0] = fighter_target(c, me, TargetField::z)) > s32(r[A1])) goto noblk;
    if (s32(r[A14] = fighter_word(c, r[A8], FighterWord::getup_time)) > 0) goto noblk;
    if (b7 == P::MODE_INAIR2) goto noblk;
    if ((r[A6] >> G::PLAYER_BLOCK_BIT) & 1) goto x;
    r[A2] = fighter_word(c, r[A8], FighterWord::attack_type);
    r[A0] = fighter_word(c, me, FighterWord::roster_slot);
    r[A3] = static_cast<uint32_t>(s32(r[A0]) * s32(Dm::AT_NUM)) + r[A2];
    r[A3] = (r[A3] << 4) + A.atkcnt_t;  // the misses so far against this attack
    if ((r[A2] = rd_word(c, r[A3])) >= 10) r[A2] = 9;
    r[A2] = read_drone_rule(c, DroneRule::misses, r[A2]);
    r[A14] = (b3 - 1) << 5;
    r[A2] -= r[A14];  // less with more on the team
    random_range(c, 99);
    r[A1] = read_drone_rule(c, DroneRule::block, r[A10] >> 4) + r[A2];
    if (s32(r[A0]) >= s32(r[A1])) {
        hit(p_missb);
        set_fighter_word(c, r[A8], FighterWord::attack_time, r[A5]);  // the attack is let through
        wr_word(c, r[A3], r[A0] = rd_word(c, r[A3]) + 1);
        goto noblk;
    }
    if (s32(r[A4]) < 15) r[A4] = 15;
    r[A2] = fighter_word(c, r[A8], FighterWord::attack_type);
    if (r[A2] == Dm::AT_LEAPING) {
        random_range(c, r[A10] >> 6);
        if (r[A0] != 0) {
            hit(p_toss);
            set_fighter_word(c, r[A8], FighterWord::attack_time, r[A5]);
            r[A9] = A.slhtoss;
            goto newsc;
        }
    }
    hit(p_block);
    state.set(DroneWord::delay, r[A4]);
    state.set(DroneWord::buttons, r[A0] = kBlock);
    if (r[A2] != Dm::AT_PUPPET) goto dsabt;
    r[A0] = kBlock + kLeft + kDown;  // against a hip toss
    r[A3] = r[A4];
    r[A9] = 0;
    goto setbx;
noblk:  // a new script
    if ((r[A9] = state.saved_command(DroneCursor::action)) != 0) goto cact;
    r[A2] = 0;
    if (b6 == P::MODE_BLOCK && !((r[A6] >> G::PLAYER_PUNCH_BIT) & 1)) {
        random_range(c, 7);
        if (r[A0] == 0 && s32(r[A0] = fighter_target(c, me, TargetField::x)) <= 110 && s32(r[A0] = fighter_target(c, me, TargetField::z)) <= 40) {
            hit(p_push);
            state.set(DroneWord::buttons, r[A2] = kPunch + kBlock);
            goto x;
        }
    }
    state.set(DroneWord::buttons, r[A2]);
    if (b6 != 0) goto doact;
    if ((r[A0] = fighter_word(c, me, FighterWord::ring_level)) != 0 && (r[A0] = fighter_word(c, r[A8], FighterWord::ring_level)) == 0) {
        r[A9] = A.drn_enterring;
        goto newsc;
    }
    if (s32(r[A3] = state.word(DroneWord::behavior)) <= -3) goto pass;
    if (b7 == P::MODE_ONGROUND) goto doact;
    if (b7 == P::MODE_INAIR2) {
        r[A9] = A.drn_opinair;
        goto newsc;
    }
    if (b7 == P::MODE_RUNNING && s32(r[A0] = fighter_target(c, me, TargetField::x)) > 80) {
        r[A9] = A.drn_oprun;
        goto newsc;
    }
    r[A0] = fighter_word(c, r[A8], FighterWord::attack_time);
    r[A1] = rd_word(c, A.round_tickcount);
    if (s32(r[A0] = r[A0] - r[A1] + 15) >= 0) goto doact;
    if (s32(r[A3]) < 0) goto pass;
    random_mask(c, s32(r[A10]) > 22 * 16 ? 7 : 0x1F);
    if (c->z) goto doactpup;
pass:  // every 16 ticks: attack one in its face, now and then any
    if ((r[A0] = (rd_word(c, A.pcnt) + 1) << 28) != 0) goto x;
    r[A1] = fighter_target(c, me, TargetField::x);
    r[A14] = fighter_target(c, me, TargetField::z);
    if (s32(r[A14]) < s32(r[A1])) r[A14] = r[A1];
    if (s32(r[A14]) < 70) goto doactpup;
    if (s32(r[A0] = state.word(DroneWord::behavior) + 3) <= 0) goto x;
    r[A1] = rd_long(c, A.current_ladder);
    if (r[A1] != A.ladder) {
        random_mask(c, 0xF);
        if (c->z) goto doactpup;
    }
    if (b7 == 0) goto x;
doactpup:  // not at one held
    r[A0] = b7 - P::MODE_PUPPET2;
    if (r[A0] == 0 || (r[A0] -= P::MODE_PUPPET - P::MODE_PUPPET2) == 0 || b7 == P::MODE_HEADHELD ||
        b7 == P::MODE_HEADHOLD || b7 == P::MODE_ATTACHED)
        goto x;
doact:
    if (b6 == P::MODE_HEADHELD) goto slctscrpt;
    if (b6 == P::MODE_ONGROUND) {
        r[A9] = A.drn_roll;
        goto newsc;
    }
    if (b6 == P::MODE_INAIR2) {
        r[A9] = A.drn_inair;
        goto newsc;
    }
    if (b6 == P::MODE_ONTURNBKL) {
        r[A9] = A.drn_ontb;
        goto newsc;
    }
    if (b6 == P::MODE_DEAD) {  // random buttons
        random_mask(c, 7);
        goto butx;
    }
    if (((r[A0] = my(P::ANIMODE)) >> N::MODE_UNINT_BIT) & 1) goto x;  // (#unint)
    if (b6 == P::MODE_RUNNING) {
        r[A9] = A.drn_run;
        goto newsc;
    }
    if (b6 == P::MODE_HEADHOLD) {
        state.set(DroneWord::charge_buttons, r[A0] = 0);
        r[A3] = r[A8];
        if (combo_available(c, me)) {
            r[A9] = A.drn_combo;
            goto newsc;
        }
    }
    if ((r[A0] = state.word(DroneWord::charge_buttons)) != 0 && s32(r[A0] = state.word(DroneWord::charge_ticks)) <= 0 && b7 != P::MODE_BLOCK) {
        r[A9] = state.saved_command(DroneCursor::charged_action);  // a charged move
        goto newsc;
    }
    if (s32(r[A14] = fighter_target(c, me, TargetField::distance)) <= 200 && b7 == P::MODE_BLOCK) {  // a blocker
        if (s32(r[A14] = fighter_target(c, me, TargetField::z)) > 40 || s32(r[A14] = fighter_target(c, me, TargetField::x)) > 60) {
            r[A9] = A.drn_seekclose;
            goto newsc;
        }
        r[A9] = (r[A14] = opp(P::STICK_REL_CUR)) == G::MOVE_DOWN_LEFT ? A.m_shrtblkrdl : A.m_shrtblkr;
        goto getscrpt;
    }
    if (b7 == P::MODE_DEAD) {
        r[A9] = A.drn_oppdead;
        goto newsc;
    }
slctscrpt: {
    const auto x = s32(fighter_target(c, me, TargetField::x));
    const auto z = s32(fighter_target(c, me, TargetField::z) * 2);
    const auto distance = std::max(x, z);
    const auto band = distance < 100 ? DroneDistance::short_range :
                      distance < 180 ? DroneDistance::middle_range : DroneDistance::long_range;
    r[A2] = b6;
    r[A3] = b7;
    const auto match = match_drone_modes(c, band, fighter_word(c, me, FighterWord::character), b6, b7);
    if (!match) return false;
    r[A0] = static_cast<uint32_t>(match->own);
    r[A14] = static_cast<uint32_t>(match->opponent);
    r[A9] = r[A1] = match->options;
}
getscrpt: {
    const auto options = read_drone_options(c, r[A9]);
    if (!options) return false;
    const auto last = options->last;
    auto last_choice = static_cast<uint32_t>(last);
    if (last < 0) last_choice = s32(r[A10]) > 26 * 16 ? 1 : 0u - last_choice;
    random_range(c, last_choice);
    r[A9] = read_drone_choice(c, *options, r[A0]);
    if (c->stop) return false;
}
newsc:
    hit(p_script);
    state.set(DroneWord::script_mode, r[A0] = b6);
    if (b6 == P::MODE_HEADHOLD) {  // holding: waits a while (more with buddies; at most 65, half the time)
        hit(p_hold_delay);
        r[A3] = s32(b3) < 2 ? 1 : 22;
        random_range(c, read_drone_rule(c, DroneRule::hold, r[A10] >> 4));
        r[A3] += r[A0];
        if ((r[A0] = rd_word(c, A.pcnt) << 31) != 0 && s32(r[A3]) > 65) r[A3] = 65;
        r[A0] = 0;
        goto setbx;
    }
    if (b6 == P::MODE_HEADHELD) {  // held: waits before reversing (at most 70, half the time)
        hit(p_held_delay);
        state.set(DroneWord::charge_buttons, r[A0] = 0);
        r[A3] = b3;
        random_mask(c, 7);
        if (!c->z) r[A3] = (r[A3] - 1) << 4;
        random_range(c, read_drone_rule(c, DroneRule::reversal, r[A10] >> 4));
        r[A3] += r[A0] + 1;
        r[A0] += 1;
        if ((r[A0] = rd_word(c, A.pcnt) << 31) != 0 && s32(r[A3]) > 70) r[A3] = 70;
        r[A0] = 0;
        goto setbx;
    }
cact:  // the script goes on - unless the mode changed
    if ((r[A0] = b6) != 0 && (r[A0] -= P::MODE_BLOCK) != 0) {
        r[A0] = state.word(DroneWord::script_mode);
        r[A1] = b6;
        if (r[A0] != r[A1]) goto dsabt;
    }
    for (;;) {  // the script's steps
        const auto step = read_drone_step(c, r[A9]);
        if (!step) return false;
        r[A9] = step->next;
        switch (step->action) {
        case DroneAction::input:
            r[A0] = step->first;
            r[A3] = step->second;
            goto setbx;
        case DroneAction::pause:
            r[A0] = step->first;
            goto dsdone;
        case DroneAction::seek:
            r[A0] = 0;
            helper(c, seek);
            if (c->z) continue;
            r[A9] = step->address;
            goto dsdone;
        case DroneAction::abort_by_skill:
            r[A0] = 0;
            if (b7 == P::MODE_BLOCK) goto dsabt;
            r[A3] = step->first;
            random_range(c, 99);
            r[A3] += r[A10];
            r[A1] = read_drone_rule(c, DroneRule::repeat, r[A10] >> 4, step->first);
            if (s32(r[A0]) < s32(r[A1])) continue;
            state.set(DroneWord::delay, r[A0] = 10);
            goto dsabt;
        case DroneAction::wait:
            if (!(((r[A0] = my(P::ANIMODE)) >> N::MODE_UNINT_BIT) & 1)) continue;
            r[A9] = step->address;
            goto dsdone;
        case DroneAction::abort_on_block:
            r[A0] = 0;
            if (b7 != P::MODE_BLOCK) continue;
            goto dsabt;
        case DroneAction::charge:
            r[A0] = step->first;
            helper(c, chrg);
            break;
        case DroneAction::check_run:
            r[A0] = step->first;
            helper(c, chkrun);
            break;
        case DroneAction::call:
            r[A0] = step->first;
            if (r[A0] == S2.chrg) helper(c, chrg);
            else if (r[A0] == S2.chkrun) helper(c, chkrun);
            else if (!run_unbound_drone_action(c, r[A0], DroneAction::call)) return false;
            break;
        case DroneAction::random_jump:
            random_range(c, 99);
            r[A1] = step->first;
            r[A2] = step->second;
            if (s32(r[A0]) < s32(r[A1])) r[A9] = r[A2];
            break;
        case DroneAction::jump:
            r[A0] = 7;
            r[A9] = step->first;
            break;
        case DroneAction::code:
            hit(p_code);
            r[A0] = step->second - 7;
            if (!execute_script_code(c, step->first)) return false;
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
    r[A9] = 0;
dsdone:
    state.set_command(DroneCursor::action, r[A9]);
x:
    r[A0] = state.word(DroneWord::buttons);
butx:  // the buttons' and stick's changes
    r[A14] = state.word(DroneWord::charge_buttons);
    state.set(DroneWord::buttons, r[A0] |= r[A14]);
    r[A6] ^= r[A0];
    r[A1] = r[A6];
    state.set(DroneWord::pressed_buttons, r[A6] &= r[A0]);
    state.set(DroneWord::released_buttons, r[A1] &= ~r[A0]);
    r[A0] = state.word(DroneWord::stick);
    r[A7] ^= r[A0];
    r[A1] = r[A7];
    state.set(DroneWord::pressed_stick, r[A7] &= r[A0]);
    state.set(DroneWord::released_stick, r[A1] &= ~r[A0]);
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

}  // namespace

bool advance_drone_ai(gsp_t *c) { return run(c); }

bool calculate_drone_skill(gsp_t *c) { return calcskill(c); }

bool register_drone_ai(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_life_data(s);
    bind_drone_tables(s);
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
        {s("DRONE::__blk389.yok.code"), cd_yok, legacy_code_entry<cd_yok>, "#yok"},
        {s("DRONE::__blk389.bam.code"), cd_bam, legacy_code_entry<cd_bam>, "#bam"},
        {s("DRONE::__blk389.dnk2.code"), cd_doink, legacy_code_entry<cd_doink>, "#dnk2"},
        {s("DRONE::__blk389.run.code"), cd_run, legacy_code_entry<cd_run>, "#run"},
        {s("DRONE::drn_combo.code"), cd_combo, legacy_code_entry<cd_combo>, "drn_combo"},
        {s("DRONE::drn_seek.code"), cd_seek, legacy_code_entry<cd_seek>, "drn_seek"},
        {s("DRONE::drn_seekclose.code"), cd_seekclose, legacy_code_entry<cd_seekclose>, "drn_seekclose"},
        {s("DRONE::drn_retreat.code"), cd_retreat, legacy_code_entry<cd_retreat>, "drn_retreat"},
        {s("DRONE::__blk465.lp.code"), cd_retreat2, legacy_code_entry<cd_retreat2>, "drn_retreat 2"},
        {s("DRONE::drn_run.code"), cd_drn_run, legacy_code_entry<cd_drn_run>, "drn_run"},
        {s("DRONE::drn_oprun.code"), cd_oprun, legacy_code_entry<cd_oprun>, "drn_oprun"},
        {s("DRONE::drn_roll.code"), cd_roll, legacy_code_entry<cd_roll>, "drn_roll"},
        {s("DRONE::__blk496.lp.code"), cd_roll_strt, legacy_code_entry<cd_roll_strt>, "drn_roll 2"},
        {s("DRONE::drn_climbtb.code"), cd_climbtb, legacy_code_entry<cd_climbtb>, "drn_climbtb"},
        {s("DRONE::drn_ontb.code"), cd_ontb, legacy_code_entry<cd_ontb>, "drn_ontb"},
        {s("DRONE::drn_inair.code"), cd_inair, legacy_code_entry<cd_inair>, "drn_inair"},
        {s("DRONE::drn_opinair.code"), cd_opinair, legacy_code_entry<cd_opinair>, "drn_opinair"},
        {s("DRONE::__blk524.lp.code"), cd_opinair2, legacy_code_entry<cd_opinair2>, "drn_opinair 2"},
        {s("DRONE::drn_enterring.code"), cd_enterring, legacy_code_entry<cd_enterring>, "drn_enterring"},
        {s("DRONE::drn_taunt.code"), cd_taunt, legacy_code_entry<cd_taunt>, "drn_taunt"},
        {s("DRONE::drn_oppdead.code"), cd_oppdead, legacy_code_entry<cd_oppdead>, "drn_oppdead"},
        {s("DRONE::__blk547.lp.code"), cd_oppdead2, legacy_code_entry<cd_oppdead2>, "drn_oppdead 2"},
    };
    static_assert(std::size(bindings) == std::tuple_size_v<decltype(script_code)>);
    std::copy(std::begin(bindings), std::end(bindings), script_code.begin());
    if (!error.empty()) return false;
    for (const auto &site : bindings)
        if (!gsp_native_register(site.address, 1, site.original, site.name)) {
            error = std::string("cannot register the drone script code ") + site.name;
            return false;
        }
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : {std::tuple{A.entry, &entry<run>, "drone_main (C++)"},
                                         std::tuple{H.seek, &leaf<seek>, "drone_seek (C++)"},
                                         std::tuple{H.seek2, &leaf<seek2>, "drone_seek2 (C++)"},
                                         std::tuple{H.seekxz, &leaf<seekxz>, "drone_seekxz (C++)"},
                                         std::tuple{H.seekdirdist, &entry<seekdirdist>, "drone_seekdirdist (C++)"},
                                         std::tuple{H.calcskill, &entry<calcskill>, "drone_calcskill (C++)"},
                                         std::tuple{S2.rnd, &leaf<rnd_leaf>, "rnd (DRONE, C++)"},
                                         std::tuple{S2.rndrng0, &leaf<rndrng0_leaf>, "rndrng0 (DRONE, C++)"},
                                         std::tuple{S2.chrg, &leaf<chrg>, "drone_chrg (C++)"},
                                         std::tuple{S2.chkrun, &leaf<chkrun>, "drone_chkrun (C++)"}})
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}

}  // namespace wwf::game
