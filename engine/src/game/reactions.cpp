// REACT*.ASM: how a wrestler reacts to the hit that landed on him (a13 = the one hit, a10 = the attacker).
//
// wrestler_hit picks the reaction from the attack mode's table. A reaction checks the victim's mode (a block turns
// the hit into a flail), plays the wrestler's sounds (WRSNDX), sets his animation by wrestler (FACETBL), and his
// fall or push velocities away from the attacker. Some reactions also change the strike's damage or movement.
#include "game/fighter_motion.h"
#include "game/ropes.h"
#include "game/screen_shake.h"
#include "game/mproc.h"
#include "game/reactions.h"
#include "game/reaction_animations.h"
#include "game/combat_rules.h"

#include <iterator>
#include <string>

#include "game/display.h"
#include "game/particles.h"
#include "game/getup_meter.h"
#include "game/lifebar.h"
#include "game/sound_effects.h"
#include "game/announcer_queue.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace S = eq::sound_h;
namespace Sp = eq::special;
namespace D = eq::damage;
namespace G = eq::game;

struct {
    uint32_t damage_pending;
    uint32_t shn_combo_run_stomp, shn_run_stomp, dnk_belly, und_flying_butt_drop, lex_flying_ground_punch;
    uint32_t new_victim_movedir, slide_offscr, wres_slave_anim, pcnt;
    uint32_t ditch_meter_entry, goto_stand_anim, aborted_attach_anim, lex_flying_kick, lex_super_kick;
    uint32_t splat_table;
} a;

struct ImpactAnimations { uint32_t fall_back, hit_on_ground; };
ImpactAnimations impact_animations[S::W_LUGER + 1];

constexpr uint32_t kSaltProjectileId = 2;

native::Probe p_blocked("reactions: blocked: flail"), p_alive("reactions: still alive: mode normal"),
    p_dead("reactions: no life left"), p_teammates("reactions: undertaker lifted by teammates check"),
    p_flight("reactions: no live teammates: sent up"), p_left("reactions: falls left"),
    p_ignored("reactions: elbow drop on a standing wrestler: ignored"), p_ground("reactions: hit on the ground"),
    p_knockdown("reactions: low: knocked down"), p_fall_back("reactions: high: falls back"),
    p_push_block("reactions: gut push into a block"), p_last_point("reactions: push on the last point: no damage"),
    p_repeat("reactions: combo uppercut repeated"), p_face("reactions: face hit"),
    p_drop_kick("reactions: drop kick knocks back"), p_bounce("reactions: a dive bounces off the body"),
    p_combo_stomp("reactions: combo stomp turns him round"), p_run_miss("reactions: running hit misses in z"),
    p_run_yoko("reactions: Yokozuna's run knocks down"), p_run_dizzy("reactions: dizzy runner staggers back"),
    p_run_meter("reactions: runner's getup meter slides away"), p_puppet("reactions: held as a puppet"),
    p_puppet_out("reactions: puppet2 with no getup time"), p_toss_block("reactions: toss blocked"),
    p_kod("reactions: knocked out: wakes"), p_let_go("reactions: lets go of the one he holds"),
    p_ditch_meter("reactions: runner's getup meter ditched"), p_block_hit("reactions: block_hit"),
    p_block_flail("reactions: block_hit_flail"), p_sixth("reactions: sixth punch in a row"),
    p_headbutt("reactions: standing headbutt to the face"),
    p_turnbuckle("reactions: hit on a turnbuckle"), p_burn("reactions: napalm burns him"),
    p_salt("reactions: salt hits him"), p_salt_blocked("reactions: salt blocked: Yokozuna told"),
    p_reaper("reactions: reaper damage"), p_spirit("reactions: spirit immobilizes"),
    p_pulled("reactions: spirit pulls him in"), p_pulled_far("reactions: pulled from far: pushed back"),
    p_dying("reactions: aborted attach: dead or dying");

// SETMODE m (a0 kept).
void setmode(gsp_t *c, uint32_t fighter, uint32_t mode)
{
    if (fighter_word(c, fighter, FighterWord::mode) != P::MODE_DEAD) set_fighter_word(c, fighter, FighterWord::mode, mode);
    set_result_flags(c, c->r[A0]);
}

uint32_t reaction_script(gsp_t *c, uint32_t fighter, ReactionAnimation reaction)
{
    return reaction_animation(reaction, fighter_word(c, fighter, FighterWord::character));
}

bool anim1a(gsp_t *c, uint32_t fighter, uint32_t script)
{
    const Frame f(c);
    c->r[A0] = script;
    return start_fighter_animation(c, fighter, script, AnimationStart::restart, nullptr, 0);
}

// Away from the attacker: a2 to the right if the attacker is on his left, else negated (cmp a0,a1 / jrgt).
bool victim_is_right(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto attacker_x = rd_word(c, actors.attacker + P::OBJ_XPOSINT);
    const auto victim_x = rd_word(c, actors.victim + P::OBJ_XPOSINT);
    r[A0] = attacker_x;
    r[A1] = victim_x;
    gsp_sub(c, victim_x, attacker_x, 0);
    return victim_x > attacker_x;  // both are 16-bit positions, so the signed "greater" is the plain one
}

void away_x(gsp_t *c, StrikeActors actors, uint32_t speed)
{
    c->r[A2] = speed;
    if (!victim_is_right(c, actors)) {
        native::hit(p_left);
        speed = gsp_sub(c, 0, speed, 0);
    }
    c->r[A2] = speed;
    wr_long(c, actors.victim + P::OBJ_XVEL, speed);
}

bool collis_off(gsp_t *c, uint32_t attacker)
{
    disable_hit_check(c, attacker);
    return true;
}

bool recoil_from_block(gsp_t *c, StrikeActors actors);
bool flail_from_block(gsp_t *c, StrikeActors actors);
bool high_up(gsp_t *c, uint32_t victim);
// CALLA of a reaction rewritten here (one level deeper).
template <bool (*F)(gsp_t *, StrikeActors)>
bool direct(gsp_t *c, StrikeActors actors)
{
    const Frame frame(c);
    return F(c, actors);
}

bool start_recovery(gsp_t *c, StrikeActors actors)
{
    return call_cpp<set_strike_recovery>(c, {}, 1, actors);
}

bool comment_on_strike(gsp_t *c, MoveComment kind, StrikeActors actors)
{
    return call_cpp<request_strike_comment>(c, {}, 1, kind, actors);
}

// A blocking victim: the caller hands the hit to block_hit / block_hit_flail.
bool blocked(gsp_t *c, uint32_t victim)
{
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    c->r[A1] = mode;
    gsp_sub(c, mode, P::MODE_BLOCK, 0);
    if (mode != P::MODE_BLOCK) return false;
    native::hit(p_blocked);
    return true;
}

// The fall back of both uppercuts, up to the y velocity.
bool uppercut_fall(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto victim = actors.victim;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) native::hit(p_dead);
    else {
        native::hit(p_alive);
        setmode(c, victim, P::MODE_NORMAL);
    }
    if (!play_fighter_move_sound(c, victim, S::UPRCUT_L1) || !play_fighter_move_sound(c, victim, S::UPRCUT_L2)) return false;
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    {
        Frame frame(c);
        flash_wrestling_screen(c, FlashColor::white);
    }
    set_fighter_word(c, victim, FighterWord::roll_position, r[A0] = 0);
    c->z = 1;
    return start_recovery(c, actors);
}

// AMODE_UPRCUT: knocked back and up (higher for Yokozuna's and the Undertaker's victims; with no live teammates,
// the Undertaker sends him flying).
bool hit_uprcut(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    if (blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    if (!uppercut_fall(c, actors)) return false;
    auto lift = 0x000F0000u;
    const auto id = fighter_word(c, actors.attacker, FighterWord::character);
    r[A14] = id;
    if (gsp_sub(c, id, S::W_YOKO, 0)) {
        lift = 0x000D0000u;
        if (!gsp_sub(c, id, S::W_TAKER, 0)) {
            native::hit(p_teammates);
            bool teammate;
            {
                Frame frame(c);
                teammate = has_teammate(c, actors.victim, Teammates::living);
            }
            lift = 0x000B0000u;
            if (!teammate) {
                native::hit(p_flight);
                lift = 0x00120000u;
            }
        }
    }
    wr_long(c, actors.victim + P::OBJ_YVEL, r[A0] = lift);
    away_x(c, actors, 0x00020000u);
    return collis_off(c, actors.attacker);
}

// AMODE_UPRCUT2 (the combo's): the same fall, uninterruptible; a lower lift once the attacker repeats it.
bool hit_combo_uprcut(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    if (blocked(c, actors.victim)) return direct<recoil_from_block>(c, actors);
    if (!uppercut_fall(c, actors)) return false;
    fighter_track(c, actors.victim, FighterTrack::main).write(TrackWord::mode, N::MODE_UNINT | N::MODE_NOAUTOFLIP | N::MODE_OVERLAP);
    const auto hitter = rd_long(c, actors.victim + P::WHOHITME);
    r[A1] = hitter;
    const auto repeat = gsp_sub(c, rd_word(c, hitter + P::RPT_COUNT), 1, 0);
    r[A2] = repeat;
    auto lift = 0x00070000u;
    if (repeat) {
        native::hit(p_repeat);
        lift = 0x00030000u;
    }
    wr_long(c, actors.victim + P::OBJ_YVEL, r[A0] = lift);
    away_x(c, actors, 0x00018000u);
    return collis_off(c, actors.attacker);
}

// AMODE_LBOWDROP: only on one lying down.
bool hit_lbowdrop(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    const auto mode = fighter_word(c, actors.victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_NORMAL, 0) || !gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
        native::hit(p_ignored);
        effects.damage = 0;
        r[A14] = 0;
        c->z = 1;
        return collis_off(c, actors.attacker);
    }
    if (!play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L1) || !play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L2)) return false;
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x33}})) return false;
    collis_off(c, actors.attacker);
    return anim1a(c, actors.victim, fighter_impact_animation(c, actors.victim, ImpactAnimation::hit_on_ground)) && collis_off(c, actors.attacker);
}

// AMODE_BLBOWDROP (the big one, from above): a scream; on the ground the hit; standing low - knocked down, high -
// falls back and away.
bool hit_blbowdrop(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (!call_cpp<play_wrestler_scream>(c)) return false;
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2) ||
        !play_fighter_move_sound(c, victim, S::LBOWDROP_L1) || !play_fighter_move_sound(c, victim, S::LBOWDROP_L2))
        return false;
    collis_off(c, attacker);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0) || !gsp_sub(c, mode, P::MODE_DEAD, 0)) {
        native::hit(p_ground);
        return anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::hit_on_ground)) && collis_off(c, attacker);
    }
    setmode(c, victim, P::MODE_NORMAL);
    if (!high_up(c, victim)) {
        native::hit(p_knockdown);
        return start_recovery(c, actors) && anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::knockdown)) &&
            collis_off(c, attacker);
    }
    native::hit(p_fall_back);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x43}})) return false;
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    collis_off(c, attacker);
    away_x(c, actors, 0x00030000u);
    wr_long(c, victim + P::OBJ_YVEL, r[A0] = 0xFFFD0000u);  // -30000h
    return true;
}

bool hit_rets(gsp_t *, StrikeActors) { return true; }  // hit_grabhold, hit_grabfling

// The push (after its own start): loses balance away from the attacker; on his last point of health, no damage.
bool push_tail(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    away_x(c, actors, 0x00080000u);
    if (!play_fighter_move_sound(c, actors.victim, S::PUSH_L1) || !play_fighter_move_sound(c, actors.victim, S::PUSH_L2)) return false;
    const auto health = read_player_health(c, fighter_word(c, actors.victim, FighterWord::roster_slot));
    r[A0] = gsp_sub(c, health, 1, 0);
    if (health == 1) {
        native::hit(p_last_point);
        effects.damage = 0;
        r[A0] = 0;
        c->z = 1;
    }
    return collis_off(c, actors.attacker);
}

bool push_start(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    setmode(c, actors.victim, P::MODE_NORMAL);
    wr_long(c, actors.attacker + P::OBJ_XVEL, r[A0] = 0);  // the attacker stops
    c->z = 1;
    return anim1a(c, actors.victim, reaction_script(c, actors.victim, ReactionAnimation::lose_balance)) && push_tail(c, actors, effects);
}

bool hit_gutpush(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    if (blocked(c, actors.victim)) {
        native::hit(p_push_block);
        wr_long(c, actors.victim + P::OBJ_XVEL, c->r[A0] = 0);
        c->z = 1;
        const Frame frame(c);
        return flail_from_block(c, actors);
    }
    return push_start(c, actors, effects);
}


// FACE24TBL tbl: a0 = the wrestler's "2" entry, or the "4" one when he does not face up (a14 = FACING_DIR).
uint32_t facing_script(gsp_t *c, uint32_t wrestler, FacingReactionAnimation reaction)
{
    const auto id = fighter_word(c, wrestler, FighterWord::character);
    const auto facing = fighter_word(c, wrestler, FighterWord::facing);
    c->r[A14] = facing;
    return facing_reaction_animation(reaction, id, (facing & G::MOVE_UP) != 0);
}

// SETMODE NORMAL unless his life is gone (GETLIFE / jrz).
bool normal_if_alive(gsp_t *c, uint32_t victim)
{
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) native::hit(p_dead);
    else {
        native::hit(p_alive);
        setmode(c, victim, P::MODE_NORMAL);
    }
    return true;
}

// How high above his floor he is: OBJ_YPOSINT - GROUND_Y >= 20 (cmpi / jrge).
bool high_up(gsp_t *c, uint32_t victim)
{
    auto &r = c->r;
    const auto y = rd_word(c, victim + P::OBJ_YPOSINT), ground = fighter_word(c, victim, FighterWord::ground_height);
    r[A0] = ground;
    const auto height = gsp_sub(c, y, ground, 0);
    r[A14] = height;
    gsp_sub(c, height, 20, 0);
    return static_cast<int32_t>(height) >= 20;
}

// ---- REACT3 ----

// AMODE big boot: a face hit (and a scream) - or, at a runner (by chance) or one in the air, a drop kick that
// knocks him back.
bool hit_bigboot(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto victim = actors.victim;
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A1] = mode;
    bool drop = false;
    if (!gsp_sub(c, mode, P::MODE_RUNNING, 0)) {
        drop = !roll_chance(c, 100);  // jrhi #face
    } else if (!gsp_sub(c, mode, P::MODE_INAIR, 0)) {
        drop = true;
    }
    if (!drop) {
        native::hit(p_face);
        if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
        if (read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) {
            if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2) ||
                !call_cpp<play_wrestler_scream>(c)) return false;
            setmode(c, victim, P::MODE_NORMAL);
            if (!anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2))) return false;
        }
        return collis_off(c, actors.attacker);
    }
    native::hit(p_drop_kick);
    if (!comment_on_strike(c, MoveComment::drop_kick, actors) || !play_fighter_move_sound(c, victim, S::LBOWDROP_L1) ||
        !play_fighter_move_sound(c, victim, S::LBOWDROP_L2) || !normal_if_alive(c, victim)) return false;
    set_fighter_word(c, victim, FighterWord::roll_position, r[A0] = 0);
    c->z = 1;
    if (!start_recovery(c, actors) || !anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    away_x(c, actors, 0x00030000u);
    return collis_off(c, actors.attacker);
}

// AMODE knee: blocked; else a mid hit, the knee animation, and the attacker slows to an eighth.
bool hit_knee(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<recoil_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::mid_hit, actors)) return false;
    if (read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) {
        if (!play_fighter_move_sound(c, victim, S::KICK_L1) || !play_fighter_move_sound(c, victim, S::KICK_L2)) return false;
        setmode(c, victim, P::MODE_NORMAL);
        if (!anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::knee_hit))) return false;
        const auto velocity = gsp_sra(c, rd_long(c, attacker + P::OBJ_XVEL), 3);
        wr_long(c, attacker + P::OBJ_XVEL, r[A0] = velocity);
    }
    return collis_off(c, attacker);
}

// Knees to the head: up and the quick knee hit.
bool hit_headknees(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (!play_fighter_move_sound(c, victim, S::KICK_L1) || !play_fighter_move_sound(c, victim, S::KICK_L2)) return false;
    wr_long(c, victim + P::OBJ_YVEL, c->r[A0] = 0x00040000u);
    return anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::quick_knee)) && collis_off(c, actors.attacker);
}

// The boxing punch: knocked back and down for five seconds.
bool hit_boxpunch(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors) || !play_fighter_move_sound(c, victim, S::FLYKICK_L1) ||
        !play_fighter_move_sound(c, victim, S::FLYKICK_L2) || !normal_if_alive(c, victim)) return false;
    set_fighter_word(c, victim, FighterWord::getup_time, c->r[A0] = 5 * eq::display::TSEC);
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    away_x(c, actors, 0x00040000u);
    return collis_off(c, actors.attacker);
}

// ---- REACT4 ----

// A body that lands on the attacker's dive bounces him (a dive of Doink's, the Undertaker's - and Lex's, higher):
// up, along z, stopped in x; all ropes shake and the screen quakes.
bool stomp_bounce(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    native::hit(p_bounce);
    wr_long(c, actors.attacker + P::OBJ_YVEL, 0x00050000u);
    wr_long(c, actors.attacker + P::OBJ_ZVEL, 0x00010000u);
    wr_long(c, actors.attacker + P::OBJ_XVEL, r[A0] = 0);
    c->z = 1;
    if (!shake_all_ropes(c)) return false;
    const auto saved = current_process_locals(c);
    if (c->running_slice == GSP_DIRECT_TASK &&
        try_start_screen_shake(c, actors.victim, 8, {saved.a8, saved.a9, 8, saved.a11})) {
        set_result_flags(c, actors.attacker);
        return collis_off(c, actors.attacker);
    }
    set_stack_pointer(c, stack_pointer(c) - 32);  // PUSH a10
    wr_long(c, stack_pointer(c), actors.attacker);
    const bool ok = call_cpp<start_screen_shake>(c, {{A10, 8}});
    set_stack_pointer(c, stack_pointer(c) + 32);  // PULL a10
    r[A10] = actors.attacker;
    set_result_flags(c, actors.attacker);
    return ok && collis_off(c, actors.attacker);
}

// AMODE stomp / butt stomp: only on one lying down (else no damage); the hit on the ground; sounds by the
// attacker's animation (a scream for Shawn's run stomps); some dives bounce.
bool hit_buttstomp(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    const auto mode = fighter_word(c, actors.victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_NORMAL, 0) || !gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
        native::hit(p_ignored);
        effects.damage = 0;
        r[A14] = 0;
        c->z = 1;
        return collis_off(c, actors.attacker);
    }
    collis_off(c, actors.attacker);
    r[A0] = mode;
    if (gsp_sub(c, mode, P::MODE_ONGROUND, 0) && gsp_sub(c, mode, P::MODE_DEAD, 0))
        return collis_off(c, actors.attacker);
    native::hit(p_ground);
    if (!anim1a(c, actors.victim, fighter_impact_animation(c, actors.victim, ImpactAnimation::hit_on_ground))) return false;
    const auto sounded_move = fighter_track(c, actors.attacker, FighterTrack::main).read(TrackLong::script);
    r[A0] = sounded_move;
    if (sounded_move == a.shn_combo_run_stomp || sounded_move == a.shn_run_stomp) {
        if (!call_cpp<play_wrestler_scream>(c)) return false;
    } else if (!play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L1) || !play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L2) ||
        !call_cpp<play_sound_effect>(c, {{A0, 0x43}})) {
        return false;
    }
    const auto move = fighter_track(c, actors.attacker, FighterTrack::main).read(TrackLong::script);
    r[A0] = move;
    if (move == a.dnk_belly || move == a.und_flying_butt_drop) return stomp_bounce(c, actors);
    if (move == a.lex_flying_ground_punch) {  // callr #bounce, then higher
        {
            const Frame f(c);
            if (!stomp_bounce(c, actors)) return false;
        }
        wr_long(c, actors.attacker + P::OBJ_YVEL, r[A0] = 0x00040000u);
        return true;
    }
    return collis_off(c, actors.attacker);
}

// The big stomp (and the hammer's): a scream, a hit on the ground - or knocked down / back from standing.
bool hit_bstomp(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (!call_cpp<play_wrestler_scream>(c)) return false;
    collis_off(c, attacker);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0) || !gsp_sub(c, mode, P::MODE_DEAD, 0)) {
        native::hit(p_ground);
        return anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::hit_on_ground)) && collis_off(c, attacker);
    }
    if (!call_cpp<play_wrestler_scream>(c) || !call_cpp<play_sound_effect>(c, {{A0, 0x43}}) ||
        !start_recovery(c, actors)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    bool down = !high_up(c, victim);
    if (!down) {
        const auto id = fighter_word(c, attacker, FighterWord::character);
        r[A0] = id;
        down = !gsp_sub(c, id, S::W_BAMBAM, 0);
    }
    if (down) {
        native::hit(p_knockdown);
        return anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::knockdown)) && collis_off(c, attacker);
    }
    native::hit(p_fall_back);
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    collis_off(c, attacker);
    away_x(c, actors, 0x00020000u);
    wr_long(c, victim + P::OBJ_YVEL, r[A0] = 0xFFFC0000u);  // -40000h
    return true;
}

// The second big stomp: knocked down; in a combo he is turned round and put on his floor first.
bool hit_bstomp2(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2)) return false;
    collis_off(c, attacker);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    const auto combo = rd_word(c, attacker + P::COMBO_COUNT);
    r[A0] = mode;
    r[A1] = combo;
    if (combo) {
        native::hit(p_combo_stomp);
        const auto flipped = rd_word(c, victim + P::OBJ_CONTROL) ^ eq::display::M_FLIPH;
        wr_word(c, victim + P::OBJ_CONTROL, flipped);
        wr_long(c, victim + P::OBJ_YVEL, r[A0] = 0);
        wr_word(c, victim + P::OBJ_YPOSINT, fighter_word(c, victim, FighterWord::ground_height));
    } else if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0) || !gsp_sub(c, mode, P::MODE_DEAD, 0)) {
        return collis_off(c, attacker);
    }
    if (!start_recovery(c, actors) || !call_cpp<play_wrestler_scream>(c) || !call_cpp<play_sound_effect>(c, {{A0, 0x43}}) ||
        !comment_on_strike(c, MoveComment::nasty, actors))
        return false;
    return anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::knockdown)) && collis_off(c, attacker);
}

bool hit_hammer(gsp_t *c, StrikeActors actors)
{
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x45}}) || !comment_on_strike(c, MoveComment::nasty, actors)) return false;
    if (blocked(c, actors.victim)) return direct<recoil_from_block>(c, actors);
    return hit_bstomp(c, actors);  // jruc
}

// A head hit, or - from high up - a fall back and away.
bool head_or_fall(gsp_t *c, StrikeActors actors, FacingReactionAnimation head_reaction)
{
    const auto [attacker, victim] = actors;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);
    if (!play_fighter_move_sound(c, victim, S::KICK_L1) || !play_fighter_move_sound(c, victim, S::KICK_L2)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    if (!high_up(c, victim))
        return anim1a(c, victim, facing_script(c, victim, head_reaction)) && collis_off(c, attacker);
    native::hit(p_fall_back);
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    collis_off(c, attacker);
    away_x(c, actors, 0x00030000u);
    return true;
}

bool hit_spinkick(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x43}}) || !comment_on_strike(c, MoveComment::average, actors)) return false;
    return head_or_fall(c, actors, FacingReactionAnimation::head_hit3);
}

bool hit_jumpkick(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    return head_or_fall(c, actors, FacingReactionAnimation::jump_kick_head);
}

// The clothesline: put just in front of the attacker in z, knocked down the way the attacker runs.
bool hit_cline(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::drop_kick, actors) || !play_fighter_move_sound(c, victim, S::FLYKICK_L1) ||
        !play_fighter_move_sound(c, victim, S::FLYKICK_L2) || !normal_if_alive(c, victim)) return false;
    wr_long(c, attacker + P::OBJ_ZVEL, 0);
    const auto depth = gsp_sub(c, rd_long(c, attacker + P::OBJ_ZPOS), 0x00010000u, 0);
    wr_long(c, victim + P::OBJ_ZPOS, r[A0] = depth);
    set_fighter_word(c, victim, FighterWord::roll_position, depth);
    if (!start_recovery(c, actors) || !anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::clothesline_fall))) return false;
    constexpr uint32_t speed = 0x00030000u;
    const auto direction = rd_long(c, attacker + P::OBJ_XVEL);
    set_result_flags(c, r[A0] = direction);
    const auto velocity = static_cast<int32_t>(direction) > 0 ? speed : gsp_sub(c, 0, speed, 0);
    wr_long(c, victim + P::OBJ_XVEL, r[A2] = velocity);
    return collis_off(c, attacker);
}

// ---- REACT5 ----

// ABS Rd: N from the value before, Z and V from the result.
uint32_t abs_flags(gsp_t *c, uint32_t t)
{
    c->n = static_cast<uint8_t>(t >> 31);
    const uint32_t v = (t >> 31) ? 0u - t : t;
    c->z = v == 0;
    c->v = t == 0x80000000u;
    return v;
}


bool slide_runner_meter(gsp_t *c, uint32_t meter)
{
    native::hit(p_run_meter);
    auto &r = c->r;
    const auto saved = current_process_locals(c);
    auto args = load_process_locals(c, meter);
    args.a11 = saved.a11;
    if (c->running_slice == GSP_DIRECT_TASK && try_restart_process(c, meter, G::GETUP_PID, a.slide_offscr, args))
        return true;

    set_stack_pointer(c, stack_pointer(c) - 96);
    publish_process_locals(c, args);
    const bool ok = call_cpp<transfer_process>(c, {{A0, meter}, {A1, G::GETUP_PID}, {A7, a.slide_offscr}});
    set_stack_pointer(c, stack_pointer(c) + 96);
    publish_process_locals(c, saved);
    return ok;
}

// AMODE_RUN: the runner hits - a near miss passes him by; a blocker flails; else he loses his balance (Yokozuna's
// knocks him down and back). Either way the runner bounces off - or, dizzy, staggers - and goes back the other way.
bool hit_run(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    const auto [runner, victim] = actors;
    if (!running_strike_reaches(c, actors)) {
        native::hit(p_run_miss);
        const auto movement = fighter_word(c, victim, FighterWord::move_direction);
        r[A14] = movement;
        effects.movement = static_cast<uint16_t>(movement);
        return collis_off(c, runner);
    }
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A1] = mode;
    if (!gsp_sub(c, mode, P::MODE_INAIR, 0) || !gsp_sub(c, mode, P::MODE_INAIR2, 0))
        return collis_off(c, runner);
    if (!gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
        native::hit(p_blocked);
        {
            const Frame frame(c);
            if (!flail_from_block(c, actors)) return false;
        }
        wr_long(c, victim + P::OBJ_YVEL, r[A0] = 0x00030000u);
    } else {
        r[A0] = mode;
        if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0)) return collis_off(c, runner);
        if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, runner);
        if (!play_fighter_move_sound(c, victim, S::LBOWDROP_L1) || !play_fighter_move_sound(c, victim, S::LBOWDROP_L2)) return false;
        setmode(c, victim, P::MODE_NORMAL);
        const auto id = fighter_word(c, runner, FighterWord::character);
        r[A1] = id;
        if (!gsp_sub(c, id, S::W_YOKO, 0)) {
            native::hit(p_run_yoko);
            if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
            r[A0] = 0u - eq::damage::D_GUTPUSH;
            effects.damage = -static_cast<int16_t>(eq::damage::D_GUTPUSH);
            away_x(c, actors, 0x00030000u);
        } else if (!anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::lose_balance))) {
            return false;
        }
    }
    collis_off(c, runner);
    wr_long(c, runner + P::OBJ_YVEL, r[A0] = 0x00030000u);
    set_fighter_word(c, runner, FighterWord::mode, r[A0] = P::MODE_NORMAL);
    const auto dizzy = fighter_word(c, runner, FighterWord::dizzy);
    r[A0] = dizzy;
    uint32_t bounce;
    if (dizzy) {
        native::hit(p_run_dizzy);
        wr_word(c, runner + P::RUN_TIME, r[A0] = 0);
        bounce = reaction_script(c, runner, ReactionAnimation::dizzy_bounce);
    } else {
        const auto recovery = fighter_word(c, runner, FighterWord::getup_time);
        const auto meter = recovery ? rd_long(c, runner + P::METER_PROC) : 0;
        if (meter && !slide_runner_meter(c, meter)) return false;
        wr_word(c, runner + P::RUN_TIME, r[A0] = 0);
        wr_word(c, victim + P::RUN_TIME, 0);
        set_fighter_word(c, runner, FighterWord::getup_time, 0);
        bounce = facing_script(c, runner, FacingReactionAnimation::run_bounce);
    }
    // The immediate animation callbacks still see the runner as the recipient.
    r[A10] = victim;
    r[A13] = runner;
    if (!anim1a(c, runner, bounce)) return false;
    r[A10] = runner;
    r[A13] = victim;
    constexpr uint32_t speed = 0x00030000u;
    const auto runner_x = rd_word(c, runner + P::OBJ_XPOSINT), victim_x = rd_word(c, victim + P::OBJ_XPOSINT);
    r[A0] = runner_x;
    r[A1] = victim_x;
    gsp_sub(c, victim_x, runner_x, 0);
    const auto velocity = static_cast<int32_t>(victim_x) < static_cast<int32_t>(runner_x)
                              ? speed
                              : gsp_sub(c, 0, speed, 0);
    wr_long(c, runner + P::OBJ_XVEL, r[A2] = velocity);
    return collis_off(c, runner);
}

void attach_fighters(gsp_t *c, StrikeActors actors)
{
    set_grapple_partner(c, actors.victim, actors.attacker);
    set_grapple_partner(c, actors.attacker, actors.victim);
}

// Held as the attacker's puppet: attached both ways, the slave animation, no getup time.
bool become_puppet(gsp_t *c, StrikeActors actors)
{
    native::hit(p_puppet);
    setmode(c, actors.victim, P::MODE_PUPPET);
    attach_fighters(c, actors);
    if (!anim1a(c, actors.victim, a.wres_slave_anim)) return false;
    set_fighter_word(c, actors.victim, FighterWord::getup_time, c->r[A0] = 0);
    c->z = 1;
    return collis_off(c, actors.attacker);
}

bool is_dead(gsp_t *c, uint32_t victim)
{
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    c->r[A14] = mode;
    return !gsp_sub(c, mode, P::MODE_DEAD, 0);
}

bool hit_puppet(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<recoil_from_block>(c, actors);
    return become_puppet(c, actors);
}

bool hit_puppet_noflail(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<recoil_from_block>(c, actors);
    if (is_dead(c, actors.victim)) return collis_off(c, actors.attacker);
    return become_puppet(c, actors);
}

bool hit_puppet2(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto recovery = fighter_word(c, actors.victim, FighterWord::getup_time);
    r[A0] = recovery;
    if (!recovery) {
        native::hit(p_puppet_out);
        const auto mode = fighter_track(c, actors.attacker, FighterTrack::main).read(TrackWord::mode) & ~N::MODE_STATUS;
        r[A1] = mode;
        c->z = mode == 0;
        fighter_track(c, actors.attacker, FighterTrack::main).write(TrackWord::mode, mode);
        return collis_off(c, actors.attacker);
    }
    if (is_dead(c, actors.victim)) return collis_off(c, actors.attacker);
    return become_puppet(c, actors);
}

bool hit_puppet_hdgrab(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto safe = rd_word(c, actors.victim + P::SAFE_TIME);
    r[A0] = safe;
    if (safe && blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    if (is_dead(c, actors.victim)) return collis_off(c, actors.attacker);
    set_fighter_word(c, actors.attacker, FighterWord::hit_blocker, 0);
    wr_word(c, actors.victim + P::HEAD_GRAB_TIME, r[A14] = rd_word(c, a.pcnt));
    return become_puppet(c, actors);
}

// The toss: a safe blocker blocks it; one blocking with the stick down and away from his facing too.
bool hit_puppet_toss(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto victim = actors.victim;
    const auto safe = rd_word(c, victim + P::SAFE_TIME);
    r[A0] = safe;
    bool block = false;
    if (safe) {
        block = blocked(c, victim);
    } else if (blocked(c, victim)) {
        constexpr auto horizontal = G::MOVE_LEFT | G::MOVE_RIGHT;
        const auto stick = rd_word(c, victim + P::STICK_VAL_CUR);
        const auto direction = stick & horizontal;
        r[A14] = direction;
        if (direction) {
            const auto facing = fighter_word(c, victim, FighterWord::next_facing) & horizontal;
            r[A1] = facing;
            if (gsp_sub(c, facing, direction, 0)) {
                r[A14] = stick;
                block = (stick & G::MOVE_DOWN) != 0;
            }
        }
    }
    if (block) {
        native::hit(p_toss_block);
        return direct<recoil_from_block>(c, actors);
    }
    set_fighter_word(c, actors.attacker, FighterWord::hit_blocker, r[A14] = 0);
    return become_puppet(c, actors);
}

// The backhand: Shawn's sounds differ; a head hit, or from high up a fall back.
bool hit_backhand(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    const auto other = gsp_sub(c, fighter_word(c, attacker, FighterWord::character), S::W_SHAWN, 0);
    r[A14] = other;
    if (!call_cpp<play_sound_effect>(c, {{A0, other ? 0x43u : 0x33u}}) ||
        !comment_on_strike(c, MoveComment::average, actors)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);
    if (!play_fighter_move_sound(c, victim, S::UPRCUT_L2)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    if (!high_up(c, victim))
        return anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit3)) && collis_off(c, attacker);
    native::hit(p_fall_back);
    if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    collis_off(c, attacker);
    away_x(c, actors, 0x00030000u);
    return true;
}

bool hit_earslap(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (blocked(c, victim)) return direct<recoil_from_block>(c, actors);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0x43}})) return false;
    if (read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) {
        if (!play_fighter_move_sound(c, victim, S::HDBUTT_L2)) return false;
        setmode(c, victim, P::MODE_NORMAL);
        if (!anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::earslap_head))) return false;
    }
    return collis_off(c, actors.attacker);
}

// Doink's buzzer: held to the attacker for the buzz animation.
bool hit_buzz(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (blocked(c, victim)) return direct<recoil_from_block>(c, actors);
    if (!normal_if_alive(c, victim)) return false;
    attach_fighters(c, actors);
    if (!play_fighter_move_sound(c, victim, S::PUNCH_L1) || !play_fighter_move_sound(c, victim, S::PUNCH_L2)) return false;
    return anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::buzz)) && collis_off(c, actors.attacker);
}

bool hit_haymaker(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2) ||
        !normal_if_alive(c, victim)) return false;
    if (!anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::fall_back))) return false;
    away_x(c, actors, 0x00040000u);
    return collis_off(c, actors.attacker);
}

// ---- REACT1 ----

// Every hit first: a knocked-out victim wakes; stars, debris, combo, trails and his palette reset. One holding
// someone else (not the attacker) lets go: the held one stands up or, from the air or the ground, falls. Smart
// targeting ends, a runner's getup meter goes.
bool hit_stuff(gsp_t *c, StrikeActors actors, uint32_t *projectile_depth = nullptr)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    const auto attack = fighter_word(c, attacker, FighterWord::attack_mode);
    r[A14] = attack;
    if (!gsp_sub(c, attack, P::AMODE_HITCHECK, 0)) return true;
    const auto flags = rd_word(c, victim + P::STATUS_FLAGS);
    r[A14] = flags;
    if (flags & P::M_KOD) {
        native::hit(p_kod);
        wr_word(c, victim + P::STATUS_FLAGS, (flags | P::M_NO_KO) & ~P::M_KOD);
        set_process_ticks(c, victim, r[A14] = 1);
    }
    auto reset = [&](uint32_t w) {
        wr_word(c, w + P::STARS_FLAG, r[A0] = 0);
        wr_long(c, w + P::DEBRIS_X, 0);
    };
    reset(victim);
    wr_word(c, victim + P::COMBO_COUNT, 0);
    wr_long(c, victim + P::SHADTRAIL_PROC, 0);
    wr_long(c, victim + P::ATTIMG_CUR_FRAME, 0);
    auto repaint = [&](uint32_t w) {
        wr_word(c, w + P::OBJ_PAL, rd_word(c, w + P::MY_PAL));
        const auto control = (rd_word(c, w + P::OBJ_CONTROL) & ~0xFu) | eq::sys::DMAWNZ;
        r[A14] = control;
        c->z = control == 0;
        wr_word(c, w + P::OBJ_CONTROL, control);
    };
    repaint(victim);
    const auto held = grapple_partner(c, victim);
    r[A1] = held;
    if (held) {
        set_grapple_partner(c, victim, r[A0] = 0);
        const auto link = grapple_partner(c, held);
        r[A2] = link;
        if (!gsp_sub(c, victim, link, 0) && gsp_sub(c, attacker, held, 0)) {
            native::hit(p_let_go);
            set_grapple_partner(c, held, 0);
            wr_long(c, held + P::SHADTRAIL_PROC, 0);
            wr_long(c, held + P::ATTIMG_CUR_FRAME, 0);
            reset(held);
            repaint(held);
            const auto mode = fighter_word(c, held, FighterWord::mode);
            r[A14] = mode;
            uint32_t script = 0;
            switch (mode) {
            case P::MODE_PUPPET: case P::MODE_PUPPET2: case P::MODE_NORMAL: case P::MODE_RUNNING:
            case P::MODE_HEADHELD: case P::MODE_HEADHOLD: case P::MODE_CHOKEHOLD: case P::MODE_OPPOVERHEAD:
                script = a.goto_stand_anim;
                break;
            case P::MODE_ONGROUND: case P::MODE_ATTACHED: case P::MODE_INAIR: case P::MODE_INAIR2: case P::MODE_DEAD:
                script = a.aborted_attach_anim;
                break;
            default: break;
            }
            if (script) {
                const ActorFrame actor(c, held, 1);
                wr_long(c, stack_pointer(c), victim);
                if (!anim1a(c, held, script)) return false;
                // The released fighter's animation can change the original salt operand.
                if (projectile_depth) *projectile_depth = r[A4];
            }
        }
    }
    wr_long(c, victim + P::SMART_TARGET, r[A14] = 0);
    wr_word(c, victim + P::STATUS_FLAGS, r[A14] = rd_word(c, victim + P::STATUS_FLAGS) & ~P::M_SMART_ATTACK);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_BOUNCING, 0) || !gsp_sub(c, mode, P::MODE_RUNNING, 0)) {
        native::hit(p_ditch_meter);
        // A gated trace can start at this entry even when the CPU never dispatches it.
        const auto *profile = c->block_profile;
        if (profile && profile->start == a.ditch_meter_entry && profile->started) profile->started(profile->user);
        if (!withdraw_wrestler_meter(c, victim, c->running_slice != GSP_DIRECT_TASK)) return false;
        if (projectile_depth) *projectile_depth = r[A4];
    }
    wr_word(c, victim + P::RUN_TIME, 0);
    const auto attach = grapple_partner(c, victim);
    r[A0] = attach;
    if (!attach) {
        // (the original writes through the zero pointer: low RAM, kept as it is)
        set_grapple_partner(c, victim, 0);
        wr_long(c, P::ATTACH_PROC, 0);
        wr_word(c, P::PLYRMODE, r[A14] = P::MODE_NORMAL);
    }
    return true;
}

bool legacy_hit_stuff(gsp_t *c) { return hit_stuff(c, {c->r[A10], c->r[A13]}); }

// A blocked hit pushes him back (a flail further); the block sound, the block animation.
bool block_push(gsp_t *c, StrikeActors actors, uint32_t speed, ReactionAnimation reaction)
{
    away_x(c, actors, speed);
    if (!call_cpp<play_block_impact>(c)) return false;
    return anim1a(c, actors.victim, reaction_script(c, actors.victim, reaction)) && collis_off(c, actors.attacker);
}
bool recoil_from_block(gsp_t *c, StrikeActors actors)
{
    native::hit(p_block_hit);
    return block_push(c, actors, 0x00048000u, ReactionAnimation::block);
}
bool block_hit_r(gsp_t *c) { return recoil_from_block(c, {c->r[A10], c->r[A13]}); }
bool flail_from_block(gsp_t *c, StrikeActors actors)
{
    native::hit(p_block_flail);
    return block_push(c, actors, 0x00068000u, ReactionAnimation::block_flail);
}
bool block_hit_flail_r(gsp_t *c) { return flail_from_block(c, {c->r[A10], c->r[A13]}); }

// A fall back and away from high up (cmpi 20 / jrge #fall_back), at `speed`.
bool fall_back_away(gsp_t *c, StrikeActors actors, uint32_t speed)
{
    native::hit(p_fall_back);
    const auto script = fighter_impact_animation(c, actors.victim, ImpactAnimation::fall_back);
    if (!start_fighter_animation(c, actors.victim, script, AnimationStart::restart)) return false;
    collis_off(c, actors.attacker);
    away_x(c, actors, speed);
    return true;
}

// Punch and headbutt share contact, sound and collision handling. Only the punch counts a streak.
bool face_strike(gsp_t *c, StrikeActors actors, combat::FaceStrike strike)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<recoil_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);

    const bool punch = strike == combat::FaceStrike::punch;
    if (!play_fighter_move_sound(c, victim, punch ? S::PUNCH_L1 : S::HDBUTT_L1) ||
        !play_fighter_move_sound(c, victim, punch ? S::PUNCH_L2 : S::HDBUTT_L2)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    int32_t height = 0;
    uint32_t previous = 0, combo = 0;
    if (punch) {
        const auto ground = fighter_word(c, victim, FighterWord::ground_height);
        const auto offset = rd_word(c, victim + P::OBJ_YPOSINT) - ground;
        r[A0] = ground;
        r[A14] = offset;
        height = static_cast<int32_t>(offset);
        gsp_sub(c, offset, 20, 0);
        previous = rd_word(c, victim + P::CONSECUTIVE_HITS);
        if (height < 20 && previous == 5) {
            const auto hitter = rd_long(c, victim + P::WHOHITME);
            combo = r[A14] = rd_word(c, hitter + P::COMBO_COUNT);
        }
    }
    const auto reaction = combat::face_hit_reaction(strike, height, previous, combo);
    if (reaction.animation == combat::PunchAnimation::fall_back) return fall_back_away(c, actors, 0x00030000u);
    if (punch) {
        wr_word(c, victim + P::CONSECUTIVE_HITS, reaction.streak);
        r[A0] = gsp_sub(c, previous + 1, 6, 0);
    }
    uint32_t script;
    if (reaction.animation == combat::PunchAnimation::lose_balance) {
        native::hit(p_sixth);
        script = reaction_script(c, victim, ReactionAnimation::lose_balance);
    } else {
        const bool headbutt = reaction.animation == combat::PunchAnimation::head_hit2;
        if (headbutt) native::hit(p_headbutt);
        const auto impact = headbutt ? FacingReactionAnimation::head_hit2 : FacingReactionAnimation::head_hit;
        script = facing_script(c, victim, impact);
    }
    return start_fighter_animation(c, victim, script, AnimationStart::restart) && collis_off(c, attacker);
}

bool hit_punch(gsp_t *c, StrikeActors actors) { return face_strike(c, actors, combat::FaceStrike::punch); }
bool hit_hdbutt(gsp_t *c, StrikeActors actors) { return face_strike(c, actors, combat::FaceStrike::headbutt); }

bool hit_hdbutt2(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto victim = actors.victim;
    if (!comment_on_strike(c, MoveComment::face_hit, actors) || !play_fighter_move_sound(c, victim, S::HDBUTT_L1) ||
        !play_fighter_move_sound(c, victim, S::HDBUTT_L2)) return false;
    if (!anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2))) return false;
    wr_long(c, victim + P::OBJ_YVEL, 0x0003C000u);
    wr_long(c, victim + P::OBJ_XVEL, r[A0] = 0);
    c->z = 1;
    return collis_off(c, actors.attacker);
}

bool hit_urn(gsp_t *c, StrikeActors actors)
{
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);
    if (!play_fighter_move_sound(c, victim, S::HDBUTT_L1) || !play_fighter_move_sound(c, victim, S::HDBUTT_L2)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    if (high_up(c, victim)) return fall_back_away(c, actors, 0x00030000u);
    return anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2)) && collis_off(c, attacker);
}

// The head butt that keeps him standing: no getup meter for six seconds, stopped.
bool hit_hdbutt_stay(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    if (!play_fighter_move_sound(c, victim, S::HDBUTT_L1) || !play_fighter_move_sound(c, victim, S::HDBUTT_L2)) return false;
    if (!anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2))) return false;
    collis_off(c, attacker);
    wr_word(c, victim + P::DELAY_METER, r[A14] = 6 * 60);
    wr_long(c, victim + P::OBJ_XVEL, r[A0] = 0);
    c->z = 1;
    return true;
}

// The tombstone: a scream; on the ground the hit there; standing a head hit or a fall back.
bool hit_tomb(gsp_t *c, StrikeActors actors)
{
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);
    if (!call_cpp<play_wrestler_scream>(c)) return false;
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    c->r[A14] = mode;
    if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0) || !gsp_sub(c, mode, P::MODE_DEAD, 0)) {
        native::hit(p_ground);
        return anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::hit_on_ground)) && collis_off(c, attacker);
    }
    setmode(c, victim, P::MODE_NORMAL);
    if (high_up(c, victim)) return fall_back_away(c, actors, 0x00030000u);
    return anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2)) && collis_off(c, attacker);
}

enum class KickTarget { body, head };

bool kick_reaction(gsp_t *c, StrikeActors actors, KickTarget target)
{
    auto &r = c->r;
    const auto victim = actors.victim;
    if (read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) {
        if (!play_fighter_move_sound(c, victim, S::KICK_L1) || !play_fighter_move_sound(c, victim, S::KICK_L2)) return false;
        setmode(c, victim, P::MODE_NORMAL);
        if (target == KickTarget::body) wr_word(c, victim + P::USR_VAR1, r[A0] = 0);
        const auto impact = target == KickTarget::body ? FacingReactionAnimation::body_hit : FacingReactionAnimation::speed_kick_head;
        if (!anim1a(c, victim, facing_script(c, victim, impact))) return false;
    }
    return collis_off(c, actors.attacker);
}
bool hit_super_kick(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    return comment_on_strike(c, MoveComment::mid_hit, actors) && kick_reaction(c, actors, KickTarget::body);
}
bool hit_kick(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<recoil_from_block>(c, actors);
    return comment_on_strike(c, MoveComment::mid_hit, actors) && kick_reaction(c, actors, KickTarget::body);
}

// The flying kick: the kicker rebounds (half his speed, capped) and up; a blocker flails (carry set); else
// knocked back and down (carry clear).
bool hit_flykick_r_answer(gsp_t *c, StrikeActors actors, bool &blocked_answer)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    const auto incoming = rd_long(c, attacker + P::OBJ_XVEL);
    auto rebound = abs_flags(c, gsp_sra(c, incoming, 1));
    if (gsp_sub(c, rebound, 0x00020000u, 0), static_cast<int32_t>(rebound) >= 0x00020000) rebound = 0x00040000u;
    set_result_flags(c, r[A14] = incoming);
    if ((incoming >> 31) == 0) rebound = gsp_sub(c, 0, rebound, 0);
    wr_long(c, attacker + P::OBJ_XVEL, rebound);
    wr_long(c, attacker + P::OBJ_YVEL, r[A0] = 0x00040000u);
    if (blocked(c, victim)) {
        blocked_answer = true;
        if (!direct<flail_from_block>(c, actors)) return false;
        c->c = 1;
        return true;
    }
    const auto move = fighter_track(c, attacker, FighterTrack::main).read(TrackLong::script);
    r[A14] = move;
    const bool mid = move == a.lex_flying_kick || move == a.lex_super_kick;
    if (!comment_on_strike(c, mid ? MoveComment::mid_hit : MoveComment::drop_kick, actors)) return false;
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2) ||
        !normal_if_alive(c, victim)) return false;
    set_fighter_word(c, victim, FighterWord::roll_position, r[A0] = 0);
    if (!start_recovery(c, actors) || !anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    away_x(c, actors, 0x00020000u);
    collis_off(c, attacker);
    blocked_answer = false;
    c->c = 0;
    return true;
}

bool hit_flykick_r(gsp_t *c, StrikeActors actors)
{
    bool ignored = false;
    return hit_flykick_r_answer(c, actors, ignored);
}

bool hit_bigknee(gsp_t *c, StrikeActors actors)
{
    const auto victim = actors.victim;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::drop_kick, actors) || !play_fighter_move_sound(c, victim, S::FLYKICK_L1) ||
        !play_fighter_move_sound(c, victim, S::FLYKICK_L2) || !normal_if_alive(c, victim))
        return false;
    set_fighter_word(c, victim, FighterWord::roll_position, c->r[A0] = 0);
    if (!start_recovery(c, actors) || !anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
    away_x(c, actors, 0x00040000u);
    return collis_off(c, actors.attacker);
}

// Hit on a turnbuckle: off it backwards into the air, dead animation set.
bool hit_ontbukl(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    native::hit(p_turnbuckle);
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2)) return false;
    if (!anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::turnbuckle_fall))) return false;
    setmode(c, victim, P::MODE_INAIR);
    const auto flags = rd_word(c, victim + P::STATUS_FLAGS) | P::M_DEAD_ANIM;
    wr_word(c, victim + P::STATUS_FLAGS, r[A14] = flags);
    // REACT1 loads both velocities as immediates, preserving carry from the position comparison.
    r[A2] = 0x00040000u;
    if (!victim_is_right(c, actors)) {
        native::hit(p_left);
        r[A2] = 0xfffc0000u;
    }
    wr_long(c, victim + P::OBJ_XVEL, r[A2]);
    wr_long(c, victim + P::OBJ_YVEL, r[A2] = 0x00060000u);
    return collis_off(c, attacker);
}

// The special object (a10) turns into its splat animation (PUSH a13 / a13 = a10 / PULL a13).
bool splat(gsp_t *c, ProjectileContact contact, bool delete_from_list)
{
    auto &r = c->r;
    const auto projectile = contact.projectile;
    const ActorFrame actor(c, projectile, 1);
    wr_long(c, stack_pointer(c), contact.wrestler);
    auto slot = kSaltProjectileId;
    if (delete_from_list) {
        r[A0] = projectile;
        remove_collision_object(c);
        slot = projectile_splat_slot(rd_word(c, projectile + Sp::SP_ID));
        r[A14] = a.splat_table + 32 * slot;
    }
    return call_cpp<change_particle_animation>(c, {{A0, projectile_splat_animation(slot)}});
}

// A blocked special object slides him away from it: the block sound, the block animation.
bool special_blocked(gsp_t *c, ProjectileContact contact, uint32_t speed)
{
    away_x(c, {contact.projectile, contact.wrestler}, speed);
    if (!call_cpp<play_block_impact>(c)) return false;
    return anim1a(c, contact.wrestler, reaction_script(c, contact.wrestler, ReactionAnimation::block));
}

// Knocked back to just in front of the thrower (his z less one), USR_VAR1 cleared.
bool special_knock(gsp_t *c, ProjectileContact contact, ReactionAnimation reaction)
{
    auto &r = c->r;
    setmode(c, contact.wrestler, P::MODE_NORMAL);
    const auto owner = rd_long(c, contact.projectile + Sp::SP_WRESPROC);
    wr_long(c, contact.wrestler + P::OBJ_ZPOS, r[A0] = rd_long(c, owner + P::OBJ_ZPOS) - 0x00010000u);
    if (!anim1a(c, contact.wrestler, reaction_script(c, contact.wrestler, reaction))) return false;
    wr_word(c, contact.wrestler + P::USR_VAR1, r[A0] = 0);
    return true;
}

uint32_t facing_x(gsp_t *c, uint32_t fighter, uint32_t velocity)
{
    const auto facing = fighter_word(c, fighter, FighterWord::facing);
    c->r[A14] = facing;
    return facing & G::MOVE_RIGHT ? velocity : 0u - velocity;
}

// A special object (a10: the Undertaker's spirit or reaper, Yokozuna's salt) hits a13. Salt hurts unless blocked
// (Yokozuna learns it failed) and knocks him back sanded; a spirit pulls him in without damage (immobilized, dizzy
// at the end, set up for an uppercut); a reaper does 3 damage and pushes him away. In the air no knock.
bool resolve_projectile_contact(gsp_t *c, ProjectileContact contact)
{
    auto &r = c->r;
    const auto [projectile, victim, near_depth] = contact;
    r[A10] = projectile;
    r[A13] = victim;
    r[A4] = near_depth;
    const auto clock = rd_long(c, a.pcnt);
    r[A14] = clock;
    const auto thrower = [c, projectile] { return rd_long(c, projectile + Sp::SP_WRESPROC); };
    const auto owner = thrower();
    r[A0] = owner;
    wr_long(c, owner + P::LAST_HIT_TIME, clock);
    {
        const Frame call(c);
        // The original cleanup reads the attack-mode field from the projectile process.
        if (!hit_stuff(c, {projectile, victim}, &contact.near_depth)) return false;
    }
    const auto id = rd_word(c, projectile + Sp::SP_ID);
    r[A14] = id;
    if (!gsp_sub(c, id, kSaltProjectileId, 0)) {
        native::hit(p_salt);
        const auto mode = fighter_word(c, victim, FighterWord::mode);
        r[A14] = mode;
        if (!gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
            native::hit(p_salt_blocked);
            const auto salt_owner = thrower();
            r[A0] = salt_owner;
            r[A14] = 1;
            // Yokozuna's original block response saves the incoming depth operand.
            wr_word(c, salt_owner + P::USR_VAR2, contact.near_depth);
        } else {
            if (!call_cpp<play_wrestler_scream>(c)) return false;
            if (!apply_strike_health(c, fighter_word(c, victim, FighterWord::roster_slot), projectile, -static_cast<int32_t>(D::D_SALT))) return false;
        }
        if (!splat(c, contact, false)) return false;
        const auto mode_after = fighter_word(c, victim, FighterWord::mode);
        r[A1] = mode_after;
        if (!gsp_sub(c, mode_after, P::MODE_BLOCK, 0)) return special_blocked(c, contact, 0x00030000u);
        if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return true;
        if (!special_knock(c, contact, ReactionAnimation::sanded_head)) return false;
        wr_word(c, victim + P::DELAY_METER, 8 * 60);
        wr_long(c, victim + P::OBJ_XVEL, facing_x(c, victim, 0xFFFF0000u));
        wr_long(c, victim + P::OBJ_YVEL, 0x00030000u);
        wr_long(c, victim + P::OBJ_ZVEL, 0x7000u);
        wr_long(c, projectile + Sp::SP_OBJ_ZVEL, 0x7000u);
        const auto drift = static_cast<uint32_t>(static_cast<int32_t>(rd_long(c, projectile + Sp::SP_OBJ_XVEL)) >> 1);
        wr_long(c, projectile + Sp::SP_OBJ_XVEL, r[A0] = drift);
        return true;
    }
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    r[A14] = mode;
    if (gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
        r[A14] = id;
        if (id) {
            native::hit(p_reaper);
            if (!apply_strike_health(c, fighter_word(c, victim, FighterWord::roster_slot), projectile, -3)) return false;
        } else {
            native::hit(p_spirit);
            wr_word(c, victim + P::IMMOBILIZE_TIME, r[A0] = 60);
        }
    }
    if (!splat(c, contact, true)) return false;
    const auto mode_after = fighter_word(c, victim, FighterWord::mode);
    r[A1] = mode_after;
    if (!gsp_sub(c, mode_after, P::MODE_BLOCK, 0)) return special_blocked(c, contact, 0x00020000u);
    r[A14] = mode_after;
    if (!gsp_sub(c, mode_after, P::MODE_INAIR, 0)) return true;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return true;
    if (!special_knock(c, contact, ReactionAnimation::projectile_body)) return false;
    const auto remains = rd_word(c, projectile + Sp::SP_ID);
    r[A14] = remains;
    uint32_t speed = 0;
    if (remains) speed = facing_x(c, victim, 0xFFFD0000u);
    else {
        native::hit(p_pulled);
        wr_word(c, victim + P::USR_VAR1, 1);
        wr_word(c, victim + P::DELAY_METER, 10 * 60);
        const auto distance = abs_flags(c, rd_word(c, thrower() + P::OBJ_XPOSINT) - rd_word(c, victim + P::OBJ_XPOSINT));
        r[A14] = distance;
        if (gsp_sub(c, distance, 0x5C, 0), static_cast<int32_t>(distance) >= 0x5C) {  // not jrlt: far enough to push back
            native::hit(p_pulled_far);
            speed = facing_x(c, victim, 0x00040000u);
        }
    }
    wr_long(c, victim + P::OBJ_XVEL, speed);
    wr_long(c, victim + P::OBJ_YVEL, 0x00030000u);
    wr_long(c, victim + P::OBJ_ZVEL, r[A0] = 0);
    return call_cpp<play_wrestler_scream>(c);
}

bool legacy_projectile_contact(gsp_t *c)
{
    return resolve_projectile_contact(c, {c->r[A10], c->r[A13], c->r[A4]});
}

// ANI_CODE of xxx_aborted_attach_anim: the status bit set if he is dead or bound to die.
bool dead_or_dying(gsp_t *c, uint32_t fighter)
{
    auto &r = c->r;
    const auto mode = fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode) & ~N::MODE_STATUS;
    r[A14] = mode;  // ANDNI: Z only
    c->z = mode == 0;
    fighter_track(c, fighter, FighterTrack::main).write(TrackWord::mode, mode);
    const auto dying = rd_word(c, fighter + P::I_WILL_DIE);
    set_result_flags(c, r[A14] = dying);
    if (!dying && read_player_health(c, fighter_word(c, fighter, FighterWord::roster_slot))) return true;
    native::hit(p_dying);
    const auto observed = fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode);
    set_result_flags(c, observed);
    const auto result = observed | N::MODE_STATUS;
    r[A14] = result;  // ORI: Z only
    c->z = result == 0;
    fighter_track(c, fighter, FighterTrack::main).write(TrackWord::mode, result);
    return true;
}

// ---- REACT8 ----

bool hit_shnspdkik(gsp_t *c, StrikeActors actors)
{
    if (blocked(c, actors.victim)) return direct<flail_from_block>(c, actors);
    return kick_reaction(c, actors, KickTarget::head);
}

bool hit_shnspdkik2(gsp_t *c, StrikeActors actors)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!play_fighter_move_sound(c, victim, S::FLYKICK_L1) || !play_fighter_move_sound(c, victim, S::FLYKICK_L2) ||
        !normal_if_alive(c, victim)) return false;
    wr_long(c, attacker + P::OBJ_ZVEL, r[A0] = 0);
    set_fighter_word(c, victim, FighterWord::roll_position, 0);
    if (!start_recovery(c, actors) || !anim1a(c, victim, reaction_script(c, victim, ReactionAnimation::speed_kick_fall))) return false;
    away_x(c, actors, 0x00040000u);
    return collis_off(c, attacker);
}

bool hit_hitcheck(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    effects.damage = 0;
    c->r[A14] = 0;
    c->z = 1;
    return collis_off(c, actors.attacker);
}

// The flying elbow: as the flying kick; when it lands (not blocked) the diver bounces back the other way.
bool hit_flyelbow(gsp_t *c, StrikeActors actors)
{
    bool was_blocked = false;
    {
        const Frame frame(c);
        if (!hit_flykick_r_answer(c, actors, was_blocked)) return false;
    }
    if (was_blocked) return true;
    const auto xvel = actors.attacker + P::OBJ_XVEL;
    wr_long(c, xvel, c->r[A14] = gsp_sub(c, 0, rd_long(c, xvel), 0));
    return true;
}

// ---- REACT9 ----

bool hit_rslash(gsp_t *c, StrikeActors actors)
{
    const auto [attacker, victim] = actors;
    if (blocked(c, victim)) return direct<flail_from_block>(c, actors);
    if (!comment_on_strike(c, MoveComment::face_hit, actors)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) return collis_off(c, attacker);
    if (!play_fighter_move_sound(c, victim, S::RSLASH_L1) || !play_fighter_move_sound(c, victim, S::RSLASH_L2)) return false;
    setmode(c, victim, P::MODE_NORMAL);
    if (high_up(c, victim)) return fall_back_away(c, actors, 0x00030000u);
    return anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::head_hit2)) && collis_off(c, attacker);
}

// The razor slashes to the head: a knee hit lifting him (down slash: higher, pushed 5 pixels toward the attacker
// side); no life left - a fall back.
bool slash(gsp_t *c, StrikeActors actors, bool down)
{
    auto &r = c->r;
    const auto [attacker, victim] = actors;
    if (!play_fighter_move_sound(c, victim, S::RSLASH_L1) || !play_fighter_move_sound(c, victim, S::RSLASH_L2)) return false;
    if (!read_player_health(c, fighter_word(c, victim, FighterWord::roster_slot))) {
        native::hit(p_dead);
        if (!anim1a(c, victim, fighter_impact_animation(c, victim, ImpactAnimation::fall_back))) return false;
        away_x(c, actors, 0x00040000u);
        return collis_off(c, attacker);
    }
    if (!anim1a(c, victim, facing_script(c, victim, FacingReactionAnimation::knee_hit))) return false;
    wr_long(c, victim + P::OBJ_YVEL, down ? 0x0002C000u : 0x00040000u);
    wr_long(c, victim + P::OBJ_XVEL, r[A0] = 0);
    c->z = 1;
    if (down) {
        const auto ax = rd_word(c, attacker + P::OBJ_XPOSINT), vx = rd_word(c, victim + P::OBJ_XPOSINT);
        r[A0] = ax;
        gsp_sub(c, vx, ax, 0);
        const auto shift = static_cast<int32_t>(vx) <= static_cast<int32_t>(ax) ? 5u : gsp_sub(c, 0, 5, 0);  // jrle #ok
        r[A2] = shift;
        wr_word(c, victim + P::OBJ_XPOSINT, r[A1] = gsp_add(c, vx, shift, 0));
    }
    return collis_off(c, attacker);
}
bool hit_headdslash(gsp_t *c, StrikeActors actors) { return slash(c, actors, true); }
bool hit_headuslash(gsp_t *c, StrikeActors actors) { return slash(c, actors, false); }

// Napalm: only on one lying down; he burns (dead animation).
bool hit_napalm(gsp_t *c, StrikeActors actors, StrikeEffects &effects)
{
    auto &r = c->r;
    const auto mode = fighter_word(c, actors.victim, FighterWord::mode);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_NORMAL, 0) || !gsp_sub(c, mode, P::MODE_BLOCK, 0)) {
        native::hit(p_ignored);
        effects.damage = 0;
        r[A14] = 0;
        c->z = 1;
        return collis_off(c, actors.attacker);
    }
    collis_off(c, actors.attacker);
    r[A0] = mode;
    if (!gsp_sub(c, mode, P::MODE_ONGROUND, 0) || !gsp_sub(c, mode, P::MODE_DEAD, 0)) {
        native::hit(p_burn);
        if (!anim1a(c, actors.victim, reaction_script(c, actors.victim, ReactionAnimation::burn))) return false;
        const auto flags = rd_long(c, actors.victim + P::STATUS_FLAGS) | P::M_DEAD_ANIM;
        wr_long(c, actors.victim + P::STATUS_FLAGS, r[A14] = flags);
        if (!play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L1) || !play_fighter_move_sound(c, actors.victim, S::LBOWDROP_L2) ||
            !call_cpp<play_sound_effect>(c, {{A0, 0x43}}))
            return false;
    }
    return collis_off(c, actors.attacker);
}

StrikeEffects load_strike_effects(gsp_t *c)
{
    return {static_cast<int16_t>(rd_word(c, a.damage_pending)),
            static_cast<uint16_t>(rd_word(c, a.new_victim_movedir))};
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

template <bool (*F)(gsp_t *, StrikeActors)>
int actor_entry(gsp_t *c)
{
    F(c, {c->r[A10], c->r[A13]});
    return c->stop ? 1 : returns(c);
}

using ReactionHandler = bool (*)(gsp_t *, StrikeActors, StrikeEffects &);

// Only the old address-based entry reads the compatibility words.
template <ReactionHandler F>
int effect_entry(gsp_t *c)
{
    auto effects = load_strike_effects(c);
    F(c, {c->r[A10], c->r[A13]}, effects);
    publish_strike_effects(c, effects);
    return c->stop ? 1 : returns(c);
}

// A reaction's native entry and its callable in the strike resolver.
struct Reaction {
    uint32_t mode;
    const char *symbol;
    gsp_native_fn native;
    ReactionHandler fn;
};

template <bool (*F)(gsp_t *, StrikeActors)>
bool invoke_actor_reaction(gsp_t *c, StrikeActors actors, StrikeEffects &)
{
    return F(c, actors);
}

// REACT1's attack modes index this table. Shared reactions keep their original address for legacy callers.
constexpr Reaction kAttackReactions[] = {
    {P::AMODE_PUNCH, "hit_punch", actor_entry<hit_punch>, invoke_actor_reaction<hit_punch>},
    {P::AMODE_HDBUTT, "hit_hdbutt", actor_entry<hit_hdbutt>, invoke_actor_reaction<hit_hdbutt>},
    {P::AMODE_KICK, "hit_kick", actor_entry<hit_kick>, invoke_actor_reaction<hit_kick>},
    {P::AMODE_FLYKICK, "hit_flykick", actor_entry<hit_flykick_r>, invoke_actor_reaction<hit_flykick_r>},
    {P::AMODE_GRABTHROW, "hit_grabthrow", actor_entry<hit_rets>, invoke_actor_reaction<hit_rets>},
    {P::AMODE_UPRCUT, "hit_uprcut", actor_entry<hit_uprcut>, invoke_actor_reaction<hit_uprcut>},
    {P::AMODE_LBOWDROP, "hit_lbowdrop", effect_entry<hit_lbowdrop>, hit_lbowdrop},
    {P::AMODE_GRABHOLD, "hit_grabhold", actor_entry<hit_rets>, invoke_actor_reaction<hit_rets>},
    {P::AMODE_GRABFLING, "hit_grabfling", actor_entry<hit_rets>, invoke_actor_reaction<hit_rets>},
    {P::AMODE_PUSH, "hit_push", effect_entry<push_start>, push_start},
    {P::AMODE_URN, "hit_urn", actor_entry<hit_urn>, invoke_actor_reaction<hit_urn>},
    {P::AMODE_BIGBOOT, "hit_bigboot", actor_entry<hit_bigboot>, invoke_actor_reaction<hit_bigboot>},
    {P::AMODE_KNEE, "hit_knee", actor_entry<hit_knee>, invoke_actor_reaction<hit_knee>},
    {P::AMODE_HDBUTT2, "hit_hdbutt2", actor_entry<hit_hdbutt2>, invoke_actor_reaction<hit_hdbutt2>},
    {P::AMODE_BOXPUNCH, "hit_boxpunch", actor_entry<hit_boxpunch>, invoke_actor_reaction<hit_boxpunch>},
    {P::AMODE_STOMP, "hit_buttstomp", effect_entry<hit_buttstomp>, hit_buttstomp},
    {P::AMODE_SPINKICK, "hit_spinkick", actor_entry<hit_spinkick>, invoke_actor_reaction<hit_spinkick>},
    {P::AMODE_CLINE, "hit_cline", actor_entry<hit_cline>, invoke_actor_reaction<hit_cline>},
    {P::AMODE_HEADHOLD, "hit_headhold", actor_entry<hit_rets>, invoke_actor_reaction<hit_rets>},
    {P::AMODE_JUMPKICK, "hit_jumpkick", actor_entry<hit_jumpkick>, invoke_actor_reaction<hit_jumpkick>},
    {P::AMODE_RUN, "hit_run", effect_entry<hit_run>, hit_run},
    {P::AMODE_PUPPET, "hit_puppet", actor_entry<hit_puppet>, invoke_actor_reaction<hit_puppet>},
    {P::AMODE_BACKHAND, "hit_backhand", actor_entry<hit_backhand>, invoke_actor_reaction<hit_backhand>},
    {P::AMODE_BUZZ, "hit_buzz", actor_entry<hit_buzz>, invoke_actor_reaction<hit_buzz>},
    {P::AMODE_HAYMAKER, "hit_haymaker", actor_entry<hit_haymaker>, invoke_actor_reaction<hit_haymaker>},
    {P::AMODE_BLBOWDROP, "hit_blbowdrop", actor_entry<hit_blbowdrop>, invoke_actor_reaction<hit_blbowdrop>},
    {P::AMODE_BSTOMP, "hit_bstomp", actor_entry<hit_bstomp>, invoke_actor_reaction<hit_bstomp>},
    {P::AMODE_HEADKNEES, "hit_headknees", actor_entry<hit_headknees>, invoke_actor_reaction<hit_headknees>},
    {P::AMODE_EARSLAP, "hit_earslap", actor_entry<hit_earslap>, invoke_actor_reaction<hit_earslap>},
    {P::AMODE_HAMMER, "hit_hammer", actor_entry<hit_hammer>, invoke_actor_reaction<hit_hammer>},
    {P::AMODE_BUTTSTOMP, "hit_buttstomp", effect_entry<hit_buttstomp>, hit_buttstomp},
    {P::AMODE_PUPPET2, "hit_puppet2", actor_entry<hit_puppet2>, invoke_actor_reaction<hit_puppet2>},
    {P::AMODE_PUPPET_HDGRAB, "hit_puppet_hdgrab", actor_entry<hit_puppet_hdgrab>, invoke_actor_reaction<hit_puppet_hdgrab>},
    {P::AMODE_TOMB, "hit_tomb", actor_entry<hit_tomb>, invoke_actor_reaction<hit_tomb>},
    {P::AMODE_BIGKNEE, "hit_bigknee", actor_entry<hit_bigknee>, invoke_actor_reaction<hit_bigknee>},
    {P::AMODE_SHNBFKIK, "hit_shnbfkik", actor_entry<hit_flykick_r>, invoke_actor_reaction<hit_flykick_r>},
    {P::AMODE_SHNSPDKIK, "hit_shnspdkik", actor_entry<hit_shnspdkik>, invoke_actor_reaction<hit_shnspdkik>},
    {P::AMODE_SHNSPDKIK2, "hit_shnspdkik2", actor_entry<hit_shnspdkik2>, invoke_actor_reaction<hit_shnspdkik2>},
    {P::AMODE_HITCHECK, "hit_hitcheck", effect_entry<hit_hitcheck>, hit_hitcheck},
    {P::AMODE_UPRCUT2, "hit_combo_uprcut", actor_entry<hit_combo_uprcut>, invoke_actor_reaction<hit_combo_uprcut>},
    {P::AMODE_RSLASH, "hit_rslash", actor_entry<hit_rslash>, invoke_actor_reaction<hit_rslash>},
    {P::AMODE_HEADDSLASH, "hit_headdslash", actor_entry<hit_headdslash>, invoke_actor_reaction<hit_headdslash>},
    {P::AMODE_HEADUSLASH, "hit_headuslash", actor_entry<hit_headuslash>, invoke_actor_reaction<hit_headuslash>},
    {P::AMODE_RSLASH2, "hit_rslash", actor_entry<hit_rslash>, invoke_actor_reaction<hit_rslash>},
    {P::AMODE_HDBUTT_STAY, "hit_hdbutt_stay", actor_entry<hit_hdbutt_stay>, invoke_actor_reaction<hit_hdbutt_stay>},
    {P::AMODE_FIRE_PUNCH, "hit_punch", actor_entry<hit_punch>, invoke_actor_reaction<hit_punch>},
    {P::AMODE_BSTOMP2, "hit_bstomp2", actor_entry<hit_bstomp2>, invoke_actor_reaction<hit_bstomp2>},
    {P::AMODE_GUTPUSH, "hit_gutpush", effect_entry<hit_gutpush>, hit_gutpush},
    {P::AMODE_SUPER_KICK, "hit_super_kick", actor_entry<hit_super_kick>, invoke_actor_reaction<hit_super_kick>},
    {P::AMODE_PUNCH2, "hit_punch", actor_entry<hit_punch>, invoke_actor_reaction<hit_punch>},
    {P::AMODE_HDBUTT3, "hit_urn", actor_entry<hit_urn>, invoke_actor_reaction<hit_urn>},
    {P::AMODE_LBOWDROP2, "hit_lbowdrop", effect_entry<hit_lbowdrop>, hit_lbowdrop},
    {P::AMODE_STOMP2, "hit_buttstomp", effect_entry<hit_buttstomp>, hit_buttstomp},
    {P::AMODE_PUPPET_NOFLAIL, "hit_puppet_noflail", actor_entry<hit_puppet_noflail>, invoke_actor_reaction<hit_puppet_noflail>},
    {P::AMODE_PUPPET_TOSS, "hit_puppet_toss", actor_entry<hit_puppet_toss>, invoke_actor_reaction<hit_puppet_toss>},
    {P::AMODE_NAPALM, "hit_napalm", effect_entry<hit_napalm>, hit_napalm},
};

constexpr bool attack_modes_in_order()
{
    uint32_t mode = 0;
    for (const auto &row : kAttackReactions)
        if (row.mode != mode++) return false;
    return mode == P::AMODE_NAPALM + 1;
}
static_assert(attack_modes_in_order(), "attack reactions must follow the original mode numbers");

uint32_t attack_addresses[std::size(kAttackReactions)];

constexpr struct {
    const char *symbol;
    gsp_native_fn native;
} kLegacyReactions[] = {
    {"hit_puppet_even_if_dead", actor_entry<become_puppet>},
    {"hit_stuff", entry<legacy_hit_stuff>},
    {"block_hit", entry<block_hit_r>},
    {"block_hit_flail", entry<block_hit_flail_r>},
    {"hit_ontbukl", actor_entry<hit_ontbukl>},
    {"hit_flyelbow", actor_entry<hit_flyelbow>},
    {"wrestler_hit_special", entry<legacy_projectile_contact>},
    {"__blk503#dead_or_dying", entry<react_dead_or_dying>},
};

}  // namespace

void bind_puppet_reaction(const Symbols &s) { a.wres_slave_anim = s("wres_slave_anim"); }

void bind_impact_animations(const Symbols &s)
{
    // LIFEBAR and REACT1 use the same fall and ground animations for all playable fighters.
    impact_animations[S::W_BRET] = {s("hrt_fall_back_anim"), s("hrt_hitonground_anim")};
    impact_animations[S::W_RAZOR] = {s("rzr_fall_back_anim"), s("rzr_hitonground_anim")};
    impact_animations[S::W_TAKER] = {s("und_fall_back_anim"), s("und_hitonground_anim")};
    impact_animations[S::W_YOKO] = {s("yok_fall_back_anim"), s("yok_hitonground_anim")};
    impact_animations[S::W_SHAWN] = {s("shn_fall_back_anim"), s("shn_hitonground_anim")};
    impact_animations[S::W_BAMBAM] = {s("bam_fall_back_anim"), s("bam_hitonground_anim")};
    impact_animations[S::W_DOINK] = {s("dnk_fall_back_anim"), s("dnk_hitonground_anim")};
    impact_animations[S::W_LUGER] = {s("lex_fall_back_anim"), s("lex_hitonground_anim")};
}

uint32_t impact_animation(uint32_t wrestler, ImpactAnimation impact)
{
    if (wrestler >= std::size(impact_animations)) return 0;
    const auto &animations = impact_animations[wrestler];
    return impact == ImpactAnimation::fall_back ? animations.fall_back : animations.hit_on_ground;
}

uint32_t fighter_impact_animation(gsp_t *c, uint32_t fighter, ImpactAnimation impact)
{
    return impact_animation(fighter_word(c, fighter, FighterWord::character), impact);
}

bool register_reactions(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_block_sounds(s);
    bind_wrestler_screams(s);
    bind_move_comments(s);
    bind_getup_time(s);
    bind_getup_control(s);
    bind_impact_animations(s);
    bind_reaction_animations(s);
    a = {s("hit_damage_pending")};
    bind_random(s);
    bind_special_collision_lists(s);
    bind_process_lists(s);
    bind_rope_commands(s);
    bind_screen_shake(s);
    a.shn_combo_run_stomp = s("shn_combo_run_stomp_anim");
    a.shn_run_stomp = s("shn_run_stomp_anim");
    a.dnk_belly = s("dnk_belly_anim");
    a.und_flying_butt_drop = s("und_flying_butt_drop_anim");
    a.lex_flying_ground_punch = s("lex_flying_ground_punch_anim");
    a.new_victim_movedir = s("new_victim_movedir");
    a.slide_offscr = s("slide_offscr");
    bind_puppet_reaction(s);
    a.pcnt = s("PCNT");
    a.ditch_meter_entry = s("ditch_getup_meter");
    a.goto_stand_anim = s("xxx_goto_stand_anim");
    a.aborted_attach_anim = s("xxx_aborted_attach_anim");
    a.lex_flying_kick = s("lex_flying_kick_anim");
    a.lex_super_kick = s("lex_super_kick_anim");
    a.splat_table = s("__blk235#splat_tbl");
    if (!error.empty()) return false;
    for (const auto &row : kAttackReactions) {
        const uint32_t addr = s(row.symbol);
        if (!error.empty()) return false;
        attack_addresses[row.mode] = addr;
        if (find_native(addr)) continue;
        if (!register_native(addr, 1, row.native, row.symbol)) {
            error = std::string("cannot register reaction ") + row.symbol;
            return false;
        }
    }
    for (const auto &row : kLegacyReactions) {
        const uint32_t addr = s(row.symbol);
        if (!error.empty()) return false;
        if (!register_native(addr, 1, row.native, row.symbol)) {
            error = std::string("cannot register reaction ") + row.symbol;
            return false;
        }
    }
    return true;
}

bool prepare_strike_reaction(gsp_t *c, StrikeActors actors) { return hit_stuff(c, actors); }
bool react_dead_or_dying(gsp_t *c) { return dead_or_dying(c, c->r[A13]); }
bool attach_strike_puppet(gsp_t *c, StrikeActors actors) { return become_puppet(c, actors); }
bool react_puppet_even_if_dead(gsp_t *c) { return attach_strike_puppet(c, {c->r[A10], c->r[A13]}); }
bool react_ontbukl(gsp_t *c, StrikeActors actors) { return hit_ontbukl(c, actors); }
bool react_special(gsp_t *c, ProjectileContact contact) { return resolve_projectile_contact(c, contact); }

void publish_strike_effects(gsp_t *c, const StrikeEffects &effects)
{
    wr_word(c, a.damage_pending, effects.damage);
    wr_word(c, a.new_victim_movedir, effects.movement);
}

uint32_t strike_reaction_address(uint32_t mode)
{
    return mode < std::size(kAttackReactions) ? attack_addresses[mode] : 0;
}

bool react_dispatch(gsp_t *c, uint32_t mode, StrikeActors actors, StrikeEffects &effects)
{
    const auto address = strike_reaction_address(mode);
    if (!address) {
        fault(c, program_counter(c), "invalid attack reaction mode");
        return false;
    }
    c->r[A0] = mode;
    set_result_flags(c, c->r[A1] = address);
    // In valid original tables, adding an in-range index to the base cannot carry.
    c->c = 0;
    const auto sp = stack_pointer(c);
    push_word(c, kGspBack);
    const bool ok = kAttackReactions[mode].fn(c, actors, effects);
    if (ok) set_stack_pointer(c, sp);
    return ok;
}

}  // namespace wwf::game
