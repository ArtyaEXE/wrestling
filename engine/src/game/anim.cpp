// ANIM.ASM animation interpreter and the handlers for all 131 command slots.
//
// A wrestler has two animations (ANIMODE.. and ANIMODE2..: mode, script base, script pc, tick count, current frame).
// Each tick an animation counts its frame's ticks down; at 0 it reads its script: a positive word is a frame (how
// many ticks, scaled by ANI_SPEED and halved by hyper speed, then the multi-image), a negative one a command (its
// handler; 0 is a no-op), until a frame is shown. A command handler ends by jumping back to _next_command (reload the
// pc) or _next_command1 (go on from A4), or by returning (the script waits).
//
// Command handlers: from C++ (animate_wrestler) a handler is CALLed - its return lands where the original's
// `CALLR animate` would; in the machine (at _next_command, where a handler jumped back to), it is jumped to, as the
// original does. Either way the interpreter runs at the original's stack depth.
#include "game/fighter_motion.h"
#include "game/private_coop.h"
#include "game/drone_state.h"
#include "game/integer_math.h"
#include "game/match_roster.h"
#include "game/ropes.h"
#include "game/animation_motion.h"
#include "game/animation_legacy.h"
#include "game/animation_sound.h"
#include "game/lockup.h"
#include "game/progress_ladder.h"
#include "game/animation_checks.h"
#include "game/sequence_handlers.h"
#include "game/coffin_finish.h"
#include "game/reactions.h"
#include "game/climb.h"
#include "game/walk.h"
#include "game/crowd_tracks.h"
#include "game/sound_port.h"
#include "game/held_controls.h"
#include "game/award_icons.h"
#include "game/sound_effects.h"
#include "game/announcer_queue.h"
#include "game/ladder_match.h"
#include "game/mat_sounds.h"
#include "game/screen_shake.h"
#include "game/player_hints.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/particles.h"
#include <string>
#include <tuple>
#include <array>
#include <algorithm>
#include <type_traits>

#include "game/game.h"
#include "xlat/eq.h"
#include "xlat/fighter_animation.inc"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
namespace D = eq::display;
namespace M = eq::mproc;
namespace S = eq::sound;
namespace R = eq::ring;

// The fields of an animation, from its ANIMODE (ANIM.ASM OANIMODE..).

struct Addr {
    uint32_t match_time, hyper_speed_on;
    uint32_t animate_wrestler, animate_wrestler1, animate_wrestler2, animate, next_command, next_command1,
        change_anim1, change_anim1a, change_anim2, change_anim2a;
    uint32_t round_tickcount, pcnt, combo_end_resume, combo_start_resume;
    uint32_t process_ptrs,
        right_rproc, left_rproc, reduce_bog,
        move_name_annc, allow_offscrn, p1rounds, p2rounds,
        arw_bwait, no_debris, react_debris, shadow_gen,
        royal_rumble, pstatus, num_opps, final_ptr, xxx_dead_anim,
        dam_mult, any_hits, bonus_mess, firstatt_mess, vln_left_rope, vln_right_rope,
        vln_left_matedge, vln_right_matedge, vln_left_fence, vln_right_fence, run_anims, flung_run, slowmo,
        fall_impact_table, ground_impact_table;  // set after the rest
    LockupHandlers lockup;
} A;

using native::Probe;
using native::hit;
Probe p_tick("anim (C++): a tick"), p_frame("anim (C++): a frame"), p_command("anim (C++): a command (original)"),
    p_zip("anim (C++): a no-op"), p_ended("anim (C++): ended"), p_switch("anim (C++): a new script"),
    p_same("anim (C++): the same script: kept"), p_hold("anim (C++): superslave2: holding"),
    p_code_fallback("ANI_CODE: machine fallback"),
    p_slave("anim (C++): slaveanim: the one held animated"),
    p_immobilize("anim (C++): immobilize: the one hit held"),
    p_combo_start("anim (C++): clear_combo_count: a combo starts"),
    p_shakeall("anim (C++): shakeall: the ropes shake"), p_loop_wake("anim (C++): loop: the pin announcer woken"),
    p_debris("anim (C++): debris"), p_shadowtrail("anim (C++): shadow trail started"),
    p_roll_dies("anim (C++): waitroll: dies now"), p_roll_dead("anim (C++): waitroll: dead"),
    p_roll_next("anim (C++): waitroll: the next one of the line-up"), p_roll_up("anim (C++): waitroll: up"),
    p_dmg_risk("anim (C++): damageopp: taunt bonus x4"), p_dmg_first("anim (C++): damageopp: first hit x2"),
    p_slide("anim (C++): slide_back: slides");

int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// PUSH a4,a10 .. PULL: the stack as deep as the original's, the registers back after.
struct Keep4_10 {
    gsp_t *c;
    uint32_t a4, a10;
    explicit Keep4_10(gsp_t *cpu) : c(cpu), a4(cpu->r[A4]), a10(cpu->r[A10]) { set_stack_pointer(c, stack_pointer(c) - 64); }
    ~Keep4_10()
    {
        set_stack_pointer(c, stack_pointer(c) + 64);
        c->r[A4] = a4, c->r[A10] = a10;
        GSP_NZ(c, a4); // Last MOVE in PULL a4,a10.
        c->v = 0;
    }
};

enum class Ran { Done, Handler };  // the script reached a frame (or returned) / handed a command to its handler

// Cursor in the game's bit-addressed animation data. Commands can advance it or branch.
struct AnimationCursor {
    uint32_t wrestler, slot, pc;
    unsigned callback_slots = 0;
    LeapHeight leap_height;

    AnimationTrackView track(gsp_t *c) const { return animation_track_at(c, wrestler, slot); }

    uint32_t word(gsp_t *c)
    {
        const auto value = rd_word(c, pc);
        pc += 16;
        return value;
    }

    uint32_t unsigned_word(gsp_t *c)
    {
        const auto value = read_raw(c, pc, 16);
        pc += 16;
        return value;
    }
    uint32_t addr(gsp_t *c)
    {
        const auto value = rd_long(c, pc);
        pc += 32;
        return value;
    }
};

void set_animation_effect_context(gsp_t *c, const AnimationCursor &anim)
{
    c->r[A4] = anim.pc;
    c->r[A10] = anim.slot;
    c->r[A13] = anim.wrestler;
}

// Publish the original command-entry state for direct returns and effects that still use its ABI.
void prepare_legacy_command_state(gsp_t *c, const AnimationCursor &anim, unsigned command)
{
    const auto handler = animation_command_address(c, command);
    c->r[A0] = handler;
    set_result_flags(c, handler);
    set_animation_effect_context(c, anim);
}

bool wait_one_tick(gsp_t *c, const AnimationCursor &anim)
{
    anim.track(c).write(TrackWord::ticks, 1);
    c->r[A0] = 1;
    return false;
}

// Call depth omitted by the C++ animation entry, still observed by legacy effects.
struct AnimationEffectDepth {
    gsp_t *cpu;
    uint32_t offset;

    AnimationEffectDepth(gsp_t *c, const AnimationCursor &anim) : cpu(c), offset(anim.callback_slots * 32)
    {
        set_stack_pointer(cpu, stack_pointer(cpu) - offset);
    }
    ~AnimationEffectDepth() { set_stack_pointer(cpu, stack_pointer(cpu) + offset); }
    AnimationEffectDepth(const AnimationEffectDepth &) = delete;
    AnimationEffectDepth &operator=(const AnimationEffectDepth &) = delete;
};

template <auto Effect, class... Args>
bool call_animation_effect(gsp_t *c, const AnimationCursor &anim,
                           std::initializer_list<std::pair<int, uint32_t>> regs = {}, Args... args)
{
    const AnimationEffectDepth depth(c, anim);
    return call_cpp<Effect>(c, regs, 1, args...);
}

bool play_animation_bounce_sound(gsp_t *c, const AnimationCursor &anim)
{
    const AnimationEffectDepth depth(c, anim);
    return call_mat_sound(c, MatSound::bounce);
}

// These effects take their argument in the track register and save the track on the guest stack.
template <bool (*Effect)(gsp_t *)>
bool call_animation_track_effect(gsp_t *c, const AnimationCursor &anim, uint32_t argument)
{
    const AnimationEffectDepth depth(c, anim);
    set_animation_effect_context(c, anim);
    save_register(c, anim.slot);
    if (!call_cpp<Effect>(c, {{A10, argument}})) return false;
    c->r[A10] = restore_register(c);
    return true;
}

uint32_t held_or_hit(gsp_t *c, uint32_t wrestler)
{
    const auto held = grapple_partner(c, wrestler);
    return held ? held : rd_long(c, wrestler + P::WHOIHIT);
}

// Empty commands continue after the command word already consumed by read_script.
bool ani_zip(gsp_t *, AnimationCursor &)
{
    return true;
}
// 1: the script again from its start.
bool ani_repeat(gsp_t *c, AnimationCursor &anim)
{
    anim.pc = anim.track(c).read(TrackLong::script);
    return true;
}
// 2 (mode bits): the animation's mode; some status flags cleared; a wrestler asleep (KO'd) is woken.
bool ani_setmode(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = anim.word(c);
    anim.track(c).write(TrackWord::mode, mode);
    const auto flags = rd_long(c, anim.wrestler + P::STATUS_FLAGS);
    wr_long(c, anim.wrestler + P::STATUS_FLAGS, flags & ~P::SF_CLEAR_BITS);
    const auto asleep = process_ticks(c, anim.wrestler);
    if (asleep) set_process_ticks(c, anim.wrestler, 1);
    c->r[A0] = mode;
    c->r[A14] = asleep ? 1 : 0;
    return true;
}
// 3: no velocity.
bool ani_zerovels(gsp_t *c, AnimationCursor &anim)
{
    for (auto offset : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL}) wr_long(c, anim.wrestler + offset, 0);
    c->r[A0] = 0;
    return true;
}
// 4 (mode): the wrestler's mode (not a dead one's); into a head hold, no getup meter for 9 s (unless it is held off
// longer already).
bool ani_setplyrmode(gsp_t *c, AnimationCursor &anim)
{
    const auto wrestler = anim.wrestler;
    wr_word(c, wrestler + P::CLIMBING_THRU, 0);
    const auto mode = anim.word(c);
    const auto previous = fighter_word(c, wrestler, FighterWord::mode);
    uint32_t delay = 0;
    if (previous != P::MODE_DEAD) {
        if (mode == P::MODE_HEADHOLD) {
            delay = rd_word(c, wrestler + P::DELAY_METER);
            if (s32(delay) < 6 * 60) {
                delay = 9 * 60;
                wr_word(c, wrestler + P::DELAY_METER, delay);
            }
        }
        set_fighter_word(c, wrestler, FighterWord::mode, mode);
    }
    // The dead animation can return through ANI_CODE before a frame overwrites these.
    c->r[A0] = mode;
    c->r[A1] = previous;
    c->r[A14] = delay;
    return true;
}
// 5 (long): the y velocity.
bool ani_set_yvel(gsp_t *c, AnimationCursor &anim)
{
    wr_long(c, anim.wrestler + P::OBJ_YVEL, anim.addr(c));
    return true;
}
// Start with a fresh contact check. Keep the existing attachment.
void begin_attack_box(gsp_t *c, uint32_t wrestler)
{
    const auto address = wrestler + P::ANIMODE;
    wr_word(c, address, read_raw(c, address, 16) & ~N::MODE_STATUS);
    wr_word(c, address, read_raw(c, address, 16) | N::MODE_CHECKHIT);
}

// 6 (attack mode, x offset and y offset, width and height): an attack starts - hits checked (MODE_CHECKHIT), none
// counted yet (MODE_STATUS); its box, 80 deep around the wrestler.
bool ani_attack_on(gsp_t *c, AnimationCursor &anim)
{
    const auto wrestler = anim.wrestler;
    set_fighter_word(c, wrestler, FighterWord::hit_blocker, 0);
    begin_attack_box(c, wrestler);
    set_fighter_word(c, wrestler, FighterWord::attack_mode, anim.unsigned_word(c));
    wr_long(c, wrestler + P::OBJ_ATTXOFF, anim.addr(c));
    wr_long(c, wrestler + P::OBJ_ATTWIDTH, anim.addr(c));
    wr_word(c, wrestler + P::OBJ_ATTZOFF, static_cast<uint32_t>(-40));
    wr_word(c, wrestler + P::OBJ_ATTDEPTH, 80);
    return true;
}
// 7: the attack is over (no more hit checks, nor waiting for a hit, nor a smart attack's target); ATTACK_TIME.
bool ani_attack_off(gsp_t *c, AnimationCursor &anim)
{
    const auto wrestler = anim.wrestler;
    const auto mode = read_raw(c, wrestler + P::ANIMODE, 16);
    fighter_track(c, wrestler, FighterTrack::main).write(TrackWord::mode, mode & ~(N::MODE_CHECKHIT | N::MODE_WAITHITOPP));
    const auto status = read_raw(c, wrestler + P::STATUS_FLAGS, 16);
    wr_word(c, wrestler + P::STATUS_FLAGS, status & ~P::M_SMART_ATTACK);
    wr_long(c, wrestler + P::SMART_TARGET, 0);
    set_fighter_word(c, wrestler, FighterWord::attack_time, read_raw(c, A.round_tickcount, 16));
    return true;
}

native::Probe run_turn("start_run_anim: reverse facing"), run_facing("start_run_anim: use facing");
native::Probe far_toss("free_toss_check: check block at distance"), flip_left("fix_bnc_flip: left of center");
native::Probe facing_up("choose_2or4: up"), fling_blocked("spunch_delay: repeat within two seconds");

// Four wrestlers' throw scripts select the animation branch with MODE_STATUS.
bool select_throw_direction(gsp_t *c)
{
    const auto mode = c->r[A13] + P::ANIMODE;
    c->r[A0] = rd_word(c, mode) & ~N::MODE_STATUS;
    c->r[A14] = fighter_word(c, c->r[A13], FighterWord::next_facing);
    GSP_NZ(c, c->r[A14]);
    c->v = c->z = 0;
    if (c->r[A14] & (1u << G::MOVE_UP_BIT)) native::hit(facing_up);
    else c->r[A0] |= N::MODE_STATUS;
    store_field(c, mode, 0, c->r[A0]);
    return true;
}

// DNKSEQ3.ASM: remember the 32-bit tick of a super punch in a match that permits Doink's fling.
bool check_fling_delay(gsp_t *c)
{
    auto &r = c->r;
    bool recent = false;
    r[A0] = rd_word(c, A.royal_rumble);
    if (!r[A0]) {
        r[A0] = gsp_sub(c, rd_word(c, A.pstatus), 3, 0);
        if (!r[A0] || !(r[A0] = gsp_sub(c, rd_word(c, A.num_opps), 1, 0))) {
            const auto saved = r[A13] + P::LAST_SPUNCH;
            r[A14] = load_field(c, saved, 1);
            const auto tick = load_field(c, A.pcnt, 1);
            store_field(c, saved, 1, tick);
            r[A0] = tick - r[A14];
            gsp_sub(c, r[A0], 120, 0);
            recent = static_cast<int32_t>(r[A0]) < 120;
        }
    }
    const auto address = r[A13] + P::ANIMODE;
    const auto mode = rd_word(c, address);
    GSP_NZ(c, mode);
    c->v = 0;
    if (recent) native::hit(fling_blocked);
    r[A1] = recent ? mode | N::MODE_STATUS : mode & ~N::MODE_STATUS;
    c->z = r[A1] == 0;
    store_field(c, address, 0, r[A1]);
    return true;
}

// A nearby opponent can be tossed. At greater depth separation the block button alone permits it.
bool check_free_toss(gsp_t *c)
{
    auto &r = c->r;
    const auto w = r[A13];
    r[A0] = fighter_track(c, w, FighterTrack::main).read(TrackWord::mode) | N::MODE_STATUS;
    const auto opponent = load_wrestler_at_slot(c, A.process_ptrs + fighter_target(c, w, TargetField::slot) * 32);
    r[A1] = load_field(c, w + P::OBJ_ZPOS, 1);
    const auto delta = load_field(c, opponent + P::OBJ_ZPOS, 1) - r[A1];
    r[A14] = (static_cast<int32_t>(delta) < 0 ? 0u - delta : delta) >> 16;
    gsp_sub(c, r[A14], 15, 0);
    if (r[A14] >= 15) {
        native::hit(far_toss);
        r[A14] = rd_word(c, w + P::BUT_VAL_CUR);
        gsp_sub(c, r[A14], G::PLAYER_BLOCK_VAL, 0);
        if (r[A14] != G::PLAYER_BLOCK_VAL) {
            r[A0] &= ~N::MODE_STATUS;
            c->z = r[A0] == 0;
        }
    }
    store_field(c, w + P::ANIMODE, 0, r[A0]);
    return true;
}

// Doink faces the middle of the ring on the bounce.
bool face_ring_center(gsp_t *c)
{
    const auto w = c->r[A13];
    const auto x = rd_word(c, w + P::OBJ_XPOSINT);
    gsp_sub(c, x, eq::ring::RING_X_CENTER, 0);
    const bool left = static_cast<int32_t>(x) < static_cast<int32_t>(eq::ring::RING_X_CENTER);
    const auto control = rd_word(c, w + P::OBJ_CONTROL);
    GSP_NZ(c, control);
    c->v = 0;
    if (left) native::hit(flip_left);
    c->r[A14] = left ? control | eq::display::M_FLIPH : control & ~eq::display::M_FLIPH;
    c->z = c->r[A14] == 0;
    store_field(c, w + P::OBJ_CONTROL, 0, c->r[A14]);
    return true;
}

// WRESTLE2.ASM start_run_anim. The stick overrides horizontal facing, while a turn retains depth direction.
bool finish_run(gsp_t *c)
{
    auto &r = c->r;
    const auto w = r[A13], facing = fighter_word(c, w, FighterWord::facing);
    constexpr auto vertical = G::MOVE_UP | G::MOVE_DOWN;
    store_field(c, w + P::USR_VAR1, 0, 0);
    store_field(c, w + P::RUN_TIME, 0, 0);
    store_field(c, w + P::MOVE_DIR, 0, facing);
    r[A1] = facing | (fighter_word(c, w, FighterWord::next_facing) & vertical);
    store_field(c, w + P::FACING_DIR, 0, r[A1]);
    const auto slot = gsp_add(c, fighter_word(c, w, FighterWord::character) * 32, A.run_anims, 0);
    r[A0] = load_field(c, slot, 1);
    if (!call_cpp<change_anim1a>(c)) return false;
    save_register(c, r[A0]);
    if (gsp_sub(c, fighter_word(c, r[A13], FighterWord::mode), P::MODE_DEAD, 0))
        store_field(c, r[A13] + P::PLYRMODE, 0, P::MODE_RUNNING);
    restore_register(c);
    r[A0] = 1;
    store_field(c, r[A13] + P::DELAY_BUTNS, 0, r[A0]);
    return true;
}

bool prepare_flung_run(gsp_t *c)
{
    const auto p = c->r[A13];
    wr_word(c, p + P::DELAY_METER, 0);
    schedule_fighter_animation_exit(c, p, FighterAnimationExit::run_after_throw);
    if (gsp_sub(c, fighter_word(c, p, FighterWord::mode), P::MODE_DEAD, 0)) set_fighter_word(c, p, FighterWord::mode, P::MODE_WAITANIM);
    c->r[A0] = gsp_sra(c, rd_long(c, p + P::OBJ_XVEL), 1);
    wr_long(c, p + P::OBJ_XVEL, c->r[A0]);
    c->r[A0] = 0;
    c->z = 1;
    wr_long(c, p + P::OBJ_ZVEL, 0);
    return true;
}

bool flip_flung_facing(gsp_t *c)
{
    const auto p = c->r[A13];
    const auto facing = fighter_word(c, p, FighterWord::facing);
    set_result_flags(c, facing);
    c->r[A14] = facing ^ (G::MOVE_LEFT | G::MOVE_RIGHT);
    c->z = !c->r[A14];
    set_fighter_word(c, p, FighterWord::facing, c->r[A14]);
    return true;
}

bool set_air_mode(gsp_t *c)
{
    const auto mode = opponent_mode(c, c->r[A13]);
    c->r[A0] = gsp_sub(c, mode, P::MODE_DEAD, 0) ? P::MODE_INAIR2 : P::MODE_INAIR;
    set_result_flags(c, c->r[A0]);
    set_fighter_word(c, c->r[A13], FighterWord::mode, c->r[A0]);
    return true;
}

bool target_hit_wrestler(gsp_t *c)
{
    const auto p = c->r[A13], flags = rd_word(c, p + P::STATUS_FLAGS);
    set_result_flags(c, flags);
    c->r[A14] = flags | P::M_SMART_ATTACK;
    c->z = 0;
    wr_word(c, p + P::STATUS_FLAGS, c->r[A14]);
    wr_long(c, p + P::SMART_TARGET, rd_long(c, p + P::WHOIHIT));
    return true;
}

bool prepare_free_toss(gsp_t *c)
{
    const auto p = c->r[A13];
    if (gsp_sub(c, fighter_word(c, p, FighterWord::mode), P::MODE_DEAD, 0)) set_fighter_word(c, p, FighterWord::mode, P::MODE_NORMAL);
    c->r[A0] = rd_long(c, p + P::WHOIHIT);
    wr_word(c, c->r[A0] + P::IMMOBILIZE_TIME, 20);
    return target_hit_wrestler(c);
}


} // namespace

bool mark_raised_arm(gsp_t *c)
{
    const auto addr = c->r[A13] + P::STATUS_FLAGS, flags = rd_long(c, addr);
    set_result_flags(c, flags);
    c->r[A14] = flags | P::M_DID_RAISEARM;
    c->z = 0;
    wr_long(c, addr, c->r[A14]);
    return true;
}

bool restore_human_control(gsp_t *c)
{
    c->r[A14] = fighter_word(c, c->r[A13], FighterWord::roster_slot);
    gsp_sub(c, c->r[A14], 2, 0);
    if (static_cast<int32_t>(c->r[A14]) < 2) {
        c->r[A14] = P::PTYPE_PLAYER;
        set_result_flags(c, c->r[A14]);
        set_fighter_word(c, c->r[A13], FighterWord::control_type, c->r[A14]);
    }
    return true;
}

namespace {
// The registration and the address entries take the 1-arg form; the overload set would be ambiguous.
bool restore_human_control_cpp(gsp_t *c) { return restore_human_control(c); }
}

bool restore_human_control(gsp_t *c, bool &answer)
{
    c->r[A14] = fighter_word(c, c->r[A13], FighterWord::roster_slot);
    answer = static_cast<uint32_t>(c->r[A14]) < 2;  // the comparison's borrow, the carry it leaves
    gsp_sub(c, c->r[A14], 2, 0);
    if (static_cast<int32_t>(c->r[A14]) < 2) {
        c->r[A14] = P::PTYPE_PLAYER;
        set_result_flags(c, c->r[A14]);
        set_fighter_word(c, c->r[A13], FighterWord::control_type, c->r[A14]);
    }
    return true;
}

namespace {

bool invoke_run_start(gsp_t *c) { return start_run_effect(c, Process(c).base); }

struct AnimationCallback {
    uint32_t address;
    bool (*invoke)(gsp_t *);
    std::optional<bool> (*spawn)(gsp_t *, const AnimationParticleCall &);
};
std::array<AnimationCallback, 34> callbacks;

struct {
    uint32_t child, wake, sleep_entry, suicide;
} spin_slam;

bool defer_spin_slam_immobilization(gsp_t *c)
{
    save_register(c, c->r[A9]);
    c->r[A9] = rd_long(c, c->r[A13] + P::WHOIHIT);
    if (!create(c, 0, spin_slam.child)) return false;
    c->r[A9] = restore_register(c);
    return true;
}

int wait_spin_slam(gsp_t *c)
{
    return sleep(c, spin_slam.sleep_entry, 10, spin_slam.wake);
}

int finish_spin_slam(gsp_t *c)
{
    set_result_flags(c, c->r[A0] = 60);
    store_field(c, c->r[A9] + P::IMMOBILIZE_TIME, 0, c->r[A0]);
    return die(c, spin_slam.suicide);
}

template<void (*F)(gsp_t *)> bool invoke_leaf(gsp_t *c) { F(c); return true; }
template<bool (*F)(gsp_t *)> bool invoke_leaf(gsp_t *c) { F(c); return true; }

template<bool (*F)(gsp_t *)> bool invoke_callback(gsp_t *c) { return call_cpp<F>(c); }

// 30 (code): calls code (A10 kept on the stack meanwhile); on from the saved pc.
bool ani_code(gsp_t *c, AnimationCursor &anim)
{
    const auto target = anim.addr(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto check = animation_check_at(target);
    // The backward-slide correction leaves the pending leap result available to the next command.
    if (check != AnimationCheck::stop_backward_slide) publish_leap_height(c, anim.leap_height);
    if (check && try_player_animation_check(c, anim.wrestler, *check)) return true;
    AnimationSoundCall sound{anim.wrestler, anim.slot, anim.pc, anim.callback_slots};
    if (const auto played = run_animation_sound(c, target, sound)) {
        anim.wrestler = sound.owner;
        anim.slot = sound.track;
        anim.pc = sound.continuation;
        return *played;
    }
    const auto callback = std::find_if(callbacks.begin(), callbacks.end(),
        [target](const AnimationCallback &item) { return item.address == target; });
    if (callback != callbacks.end() && callback->spawn && c->running_slice == GSP_DIRECT_TASK &&
        !c->trace && !c->block_profile && c->fs[0] == 16 && c->fs[1] == 32) {
        auto locals = current_process_locals(c);
        locals.a10 = anim.slot;
        const AnimationParticleCall call{{anim.wrestler, locals}, target, anim.callback_slots};
        if (const auto spawned = callback->spawn(c, call)) {
            static native::Probe direct_particles("animation particles: explicit request");
            native::hit(direct_particles);
            set_animation_effect_context(c, anim);
            set_result_flags(c, anim.slot);
            return *spawned;
        }
    }

    const AnimationEffectDepth depth(c, anim);
    set_animation_effect_context(c, anim);
    c->r[A0] = target;
    save_register(c, anim.slot);
    bool ok;
    if (check) ok = invoke_reference_animation_check(c, *check);
    else if (callback != callbacks.end()) ok = callback->invoke(c);
    else if (is_move_handler(target)) {
        const Frame move_depth(c);
        ok = run_move(c, target);
    } else if (const auto sequence = sequence_callback(target)) ok = sequence(c);
    else if (const auto pose = ladder_pose_callback(target)) ok = pose(c);
    else if (const auto coffin = coffin_animation_callback(target)) ok = coffin(c);
    else {
        hit(p_code_fallback);
        ok = call_unknown_animation_callback(c, target);
    }
    c->r[A10] = restore_register(c);
    if (!ok) return false;
    // Some callbacks deliberately update the owner or the saved continuation.
    anim.wrestler = c->r[A13];
    anim.slot = c->r[A10];
    anim.pc = anim.track(c).read(TrackLong::cursor);
    return true;
}
// 73: the animation ends (MODE_END).
bool ani_end(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 73);
    const auto previous = anim.track(c).read(TrackWord::mode);
    const auto mode = previous | N::MODE_END;
    c->r[A0] = mode;
    set_result_flags(c, previous);
    c->z = mode == 0;
    anim.track(c).write(TrackWord::mode, mode);
    return false;
}
// 38 (speed): ANI_SPEED (100h normal).
bool ani_setspeed(gsp_t *c, AnimationCursor &anim)
{
    const auto speed = anim.word(c);
    set_fighter_animation_speed(c, anim.wrestler, speed);
    c->r[A0] = speed;
    return true;
}
// 12: the image flips.
void flip_image(gsp_t *c, uint32_t wrestler)
{
    const auto control = wrestler + P::OBJ_CONTROL;
    wr_word(c, control, read_raw(c, control, 16) ^ D::M_FLIPH);
}

bool ani_xflip(gsp_t *c, AnimationCursor &anim)
{
    flip_image(c, anim.wrestler);
    return true;
}
// 17 (script): on from there.
bool ani_goto(gsp_t *c, AnimationCursor &anim)
{
    anim.pc = anim.addr(c);
    return true;
}
// 32 (script): the animation becomes that script.
bool ani_changeanim(gsp_t *c, AnimationCursor &anim)
{
    anim.pc = anim.addr(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    anim.track(c).write(TrackLong::script, anim.pc);
    return true;
}
// 44 (velocity, how): the x velocity - as is (0), by the facing (1), away from the hit (2), toward the opponent.
bool ani_set_xvel(gsp_t *c, AnimationCursor &anim)
{
    auto velocity = anim.addr(c);
    const auto relative = anim.word(c);
    if (relative) {
        const auto field = relative == 1 ? P::FACING_DIR : relative == 2 ? P::PLYR_HIT_SIDE : P::NEW_FACING_DIR;
        const auto direction = rd_word(c, anim.wrestler + field);
        if (!(direction & (1u << G::MOVE_RIGHT_BIT))) velocity = 0u - velocity;
        c->r[A14] = direction;
    }
    wr_long(c, anim.wrestler + P::OBJ_XVEL, velocity);
    c->r[A0] = velocity;
    c->r[A1] = relative > 2 ? relative - 2 : 0;
    return true;
}
// 48 (velocity, how): the z velocity - as is (0), by the facing (1), away from the hit.
bool ani_set_zvel(gsp_t *c, AnimationCursor &anim)
{
    auto velocity = anim.addr(c);
    const auto relative = anim.unsigned_word(c);
    if (relative) {
        const bool use_facing = relative == 1;
        const auto field = use_facing ? P::FACING_DIR : P::PLYR_HIT_SIDE;
        const auto positive = use_facing ? G::MOVE_DOWN : G::MOVE_UP;
        if (!(read_raw(c, anim.wrestler + field, 16) & positive)) velocity = 0u - velocity;
    }
    wr_long(c, anim.wrestler + P::OBJ_ZVEL, velocity);
    return true;
}
// 40: no x or z velocity.
bool ani_zero_xzvels(gsp_t *c, AnimationCursor &anim)
{
    wr_long(c, anim.wrestler + P::OBJ_XVEL, 0);
    wr_long(c, anim.wrestler + P::OBJ_ZVEL, 0);
    return true;
}
// 29 / 45 (script): there if a hit has (not) landed (MODE_STATUS).
bool branch_on_word(gsp_t *c, AnimationCursor &anim, uint32_t field, uint32_t mask, bool want)
{
    const auto destination = anim.addr(c);
    if (((read_raw(c, anim.wrestler + field, 16) & mask) != 0) == want) anim.pc = destination;
    return true;
}
bool ani_ifstatus(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_word(c, anim, P::ANIMODE, N::MODE_STATUS, true);
}
bool ani_ifnotstatus(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_word(c, anim, P::ANIMODE, N::MODE_STATUS, false);
}
// 22 (friction): friction on.
bool ani_friction(gsp_t *c, AnimationCursor &anim)
{
    wr_word(c, anim.wrestler + P::OBJ_FRICTION, anim.word(c));
    const auto mode = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackWord::mode) | N::MODE_FRICTION;
    fighter_track(c, anim.wrestler, FighterTrack::main).write(TrackWord::mode, mode);
    c->r[A0] = mode;
    return true;
}
// 15 / 16: gravity on / off.
bool ani_gravity_on(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = anim.wrestler + P::ANIMODE;
    wr_word(c, mode, read_raw(c, mode, 16) & ~N::MODE_NOGRAVITY);
    return true;
}
bool ani_gravity_off(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = anim.wrestler + P::ANIMODE;
    wr_word(c, mode, read_raw(c, mode, 16) | N::MODE_NOGRAVITY);
    return true;
}

uint32_t landing_partner(gsp_t *c, const AnimationCursor &anim, uint32_t &scratch)
{
    scratch = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackWord::mode);
    if (!(scratch & (1u << N::MODE_KEEPATTACHED_BIT))) return 0;
    const auto held = grapple_partner(c, anim.wrestler);
    if (!held) return 0;
    scratch = grapple_partner(c, held);
    if (scratch != anim.wrestler) return 0;
    scratch = fighter_track(c, held, FighterTrack::main).read(TrackWord::mode);
    return scratch & (1u << N::MODE_GHOST_BIT) ? 0 : held;
}

// 11: continue after the wrestler or the partner they are holding lands.
bool ani_waithitgnd(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 11);
    const auto speed = rd_long(c, anim.wrestler + P::OBJ_YVEL);
    set_result_flags(c, speed);
    if (s32(speed) > 0) return wait_one_tick(c, anim);
    if (const auto held = landing_partner(c, anim, c->r[A14])) {
        const auto y = rd_word(c, held + P::OBJ_YPOSINT);
        const auto distance = gsp_sub(c, fighter_word(c, held, FighterWord::ground_height), y, 0);
        c->r[A1] = y;
        c->r[A2] = distance;
        if (s32(distance) >= 0) {
            c->r[A0] = held;
            return play_animation_bounce_sound(c, anim);
        }
    }
    const auto y = rd_word(c, anim.wrestler + P::OBJ_YPOSINT);
    const auto ground = fighter_word(c, anim.wrestler, FighterWord::ground_height);
    c->r[A0] = y;
    c->r[A1] = ground;
    gsp_sub(c, y, ground, 0);
    if (s32(y) > s32(ground)) return wait_one_tick(c, anim);
    return play_animation_bounce_sound(c, anim);
}
// 21 (x, y, z): moved by an offset (x by the facing; the scroll follows y).
bool ani_offset(gsp_t *c, AnimationCursor &anim)
{
    auto dx = anim.unsigned_word(c);
    if (!(read_raw(c, anim.wrestler + P::FACING_DIR, 16) & G::MOVE_RIGHT)) dx = 0u - dx;
    const auto x = anim.wrestler + P::OBJ_XPOSINT;
    wr_word(c, x, read_raw(c, x, 16) + dx);

    const auto dy = anim.unsigned_word(c);
    const auto y = anim.wrestler + P::OBJ_YPOSINT;
    const auto scroll = anim.wrestler + P::SCROLL_Y;
    wr_word(c, y, read_raw(c, y, 16) + dy);
    wr_word(c, scroll, read_raw(c, scroll, 16) - dy);

    const auto dz = anim.unsigned_word(c);
    const auto z = anim.wrestler + P::OBJ_ZPOSINT;
    wr_word(c, z, read_raw(c, z, 16) + dz);
    return true;
}
// 27: faces the opponent's way (NEW_FACING_DIR).
bool ani_setfacing(gsp_t *c, AnimationCursor &anim)
{
    const auto facing = fighter_word(c, anim.wrestler, FighterWord::next_facing);
    set_fighter_word(c, anim.wrestler, FighterWord::facing, facing);
    c->r[A0] = facing;
    return true;
}
// 33 / 34: faces up / down, left or right as the image is flipped.
uint32_t facing_for_image(gsp_t *c, uint32_t wrestler, uint32_t facing)
{
    const auto control = read_raw(c, wrestler + P::OBJ_CONTROL, 16);
    return control & D::M_FLIPH ? facing ^ (G::MOVE_LEFT | G::MOVE_RIGHT) : facing;
}
bool ani_faceup(gsp_t *c, AnimationCursor &anim)
{
    set_fighter_word(c, anim.wrestler, FighterWord::facing, facing_for_image(c, anim.wrestler, G::MOVE_UP_RIGHT));
    return true;
}
bool ani_facedown(gsp_t *c, AnimationCursor &anim)
{
    set_fighter_word(c, anim.wrestler, FighterWord::facing, facing_for_image(c, anim.wrestler, G::MOVE_DOWN_RIGHT));
    return true;
}
// 95: the image flipped unless it faces right.
bool ani_set_wrestler_xflip(gsp_t *c, AnimationCursor &anim)
{
    const auto right = fighter_word(c, anim.wrestler, FighterWord::facing) & (1u << G::PLAYER_RIGHT_BIT);
    const auto flags = rd_word(c, anim.wrestler + P::OBJ_CONTROL);
    const auto flipped = right ? flags & ~D::M_FLIPH : flags | D::M_FLIPH;
    wr_word(c, anim.wrestler + P::OBJ_CONTROL, flipped);
    c->r[A14] = flipped;
    return true;
}
// 71 (buttons, script): there if all those buttons are down.
bool ani_ifbuttons(gsp_t *c, AnimationCursor &anim)
{
    const auto mask = anim.word(c);
    const auto target = anim.addr(c);
    const auto pressed = rd_word(c, anim.wrestler + P::BUT_VAL_CUR) & mask;
    if (pressed == mask) anim.pc = target;
    c->r[A0] = pressed;
    c->r[A1] = mask;
    c->r[A2] = target;
    return true;
}
// 107 (field, long): a long into one of the wrestler's fields.
bool ani_setlong(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    const auto track = anim.track(c);
    track.write(TrackLong::cursor, args + 48);
    const auto offset = static_cast<int16_t>(anim.unsigned_word(c));
    const auto value = anim.addr(c);
    wr_long(c, anim.wrestler + offset, value);
    // The destination can overlap the saved cursor itself.
    anim.pc = track.read(TrackLong::cursor);
    return true;
}
// 83 (script): there if the last hit was blocked.
bool ani_ifblocked(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_word(c, anim, P::HITBLOCKER, 0xffffu, true);
}
// 97: the button press counts cleared.
bool ani_clr_butcount(gsp_t *c, AnimationCursor &anim)
{
    anim.track(c).write(TrackLong::cursor, anim.pc);
    wr_long(c, anim.wrestler + P::PUNCHB_COUNT, 0);
    wr_long(c, anim.wrestler + P::SPUNCHB_COUNT, 0);
    wr_word(c, anim.wrestler + P::SKICKB_COUNT, 0);
    return true;
}
// 88/89 (button count field, count, script): branch on the signed count.
bool branch_on_button_count(gsp_t *c, AnimationCursor &anim, bool less)
{
    const auto args = anim.pc;
    anim.pc += 64;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto offset = static_cast<int16_t>(read_raw(c, args, 16));
    const auto count = static_cast<int16_t>(read_raw(c, anim.wrestler + offset, 16));
    const auto threshold = static_cast<int16_t>(read_raw(c, args + 16, 16));
    if ((count < threshold) == less) anim.pc = rd_long(c, args + 32);
    return true;
}
bool ani_if_butcount_lt(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_button_count(c, anim, true);
}
// 10: the link (both ways) undone; the one held, if a puppet or attached, falls to the ground.
struct DetachedWrestler {
    uint32_t held, backlink, mode;
};

DetachedWrestler detach_wrestler(gsp_t *c, uint32_t wrestler)
{
    const auto held = grapple_partner(c, wrestler);
    if (!held) return {};
    set_grapple_partner(c, wrestler, 0);
    const auto backlink = grapple_partner(c, held);
    if (backlink != wrestler) return {held, backlink, 0};

    set_grapple_partner(c, held, 0);
    auto mode = read_raw(c, held + P::PLYRMODE, 16);
    if (mode == P::MODE_PUPPET || mode == P::MODE_PUPPET2 || mode == P::MODE_ATTACHED) {
        mode = P::MODE_ONGROUND;
        set_fighter_word(c, held, FighterWord::mode, mode);
    }
    return {held, backlink, mode};
}

bool ani_detach(gsp_t *c, AnimationCursor &anim)
{
    detach_wrestler(c, anim.wrestler);
    return true;
}

// 117 (attack type, ticks): an attack is started (its type; it lasts so many ticks, 30 if none given).
bool ani_startattack(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    set_fighter_word(c, anim.wrestler, FighterWord::attack_type, read_raw(c, args, 16));
    const auto ticks = static_cast<int16_t>(read_raw(c, args + 16, 16));
    const auto now = read_raw(c, A.round_tickcount, 16);
    set_fighter_word(c, anim.wrestler, FighterWord::attack_time, now + (ticks > 0 ? ticks : 30));
    return true;
}
// 31 (mode): the screen shakes (SHAKER2; A10 kept on the stack meanwhile).
bool ani_shaker(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = rd_word(c, anim.pc);
    anim.pc += c->fs[0];
    if (c->running_slice == GSP_DIRECT_TASK &&
        try_start_screen_shake(c, anim.wrestler, mode, {c->r[A8], c->r[A9], mode, c->r[A11]})) {
        set_animation_effect_context(c, anim);
        return true;
    }
    return call_animation_track_effect<start_screen_shake>(c, anim, mode);
}
// 116 (three words: A7, A5, A6): a move counted into the combo (ADD_TO_COMBO_COUNT) - unless its victim is dead.
bool ani_add_move(gsp_t *c, AnimationCursor &anim)
{
    const auto move = anim.word(c);
    const auto argument = anim.word(c);
    const auto extra = anim.word(c);
    const auto victim = rd_long(c, anim.wrestler + P::WHOIHIT);
    const auto mode = fighter_word(c, victim, FighterWord::mode);
    auto &r = c->r;
    r[A7] = move;
    r[A5] = argument;
    r[A6] = extra;
    r[A0] = victim;
    r[A14] = mode;
    if (mode == P::MODE_DEAD) return true;

    return add_animation_combo(c, {anim.wrestler, victim, move, anim.pc, anim.slot, anim.callback_slots});
}
// 26 (sound): a sound - footsteps (run_snd) at most every 12 ticks; a negative one from the wrestler's table.
bool ani_sound(gsp_t *c, AnimationCursor &anim)
{
    const auto sound = anim.word(c);
    if (sound == eq::sound_h::run_snd) {
        const auto foot_timer = anim.wrestler + P::FOOT_PCNT;
        const auto last = rd_word(c, foot_timer);
        const auto elapsed = s32((rd_word(c, A.pcnt) & 0xffffu) - last);
        const auto distance = static_cast<uint32_t>(elapsed < 0 ? -elapsed : elapsed);
        c->r[A1] = last;
        c->r[A14] = distance;
        if (distance < 12) return true;

        const auto now = rd_word(c, A.pcnt);
        c->r[A1] = now;
        wr_word(c, foot_timer, now);
    }

    set_animation_effect_context(c, anim);
    if (s32(sound) < 0) return call_animation_effect<play_wrestler_sound>(c, anim, {{A0, sound}});
    return call_animation_effect<play_sound_effect>(c, anim, {{A0, sound}});
}

uint32_t linked_image_control(gsp_t *c, uint32_t held, uint32_t facing, bool flip)
{
    auto control = rd_word(c, held + P::OBJ_CONTROL);
    if (facing & (1u << G::PLAYER_RIGHT_BIT)) control |= D::M_FLIPH;
    else control &= ~D::M_FLIPH;
    return flip ? control ^ D::M_FLIPH : control;
}

template <void (*Measure)(gsp_t *)>
uint32_t measure_image(gsp_t *c, uint32_t image)
{
    c->r[A0] = image;
    Measure(c);
    return c->r[A0];
}

// 79 (ticks, attacker's image, table per wrestler, index): a hold - this frame for the holder, the table's frame for
// the one held (A11, linked both ways), placed against the holder (ATTACH_XOFF/YOFF from both images' part offsets,
// mirrored as they face) and flipped by the table. Then the script waits.
bool ani_superslave2(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    set_animation_effect_context(c, anim);
    anim.pc = gsp_add(c, args, 0x60, 0);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    const auto backlink = grapple_partner(c, held);
    auto &r = c->r;
    r[A14] = anim.pc;
    r[A11] = held;
    r[A0] = backlink;
    if (gsp_sub(c, backlink, anim.wrestler, 0) != 0) return false;

    hit(p_hold);
    const auto ticks = rd_word(c, args);
    const auto speed = fighter_animation_speed(c, anim.wrestler);
    anim.track(c).write(TrackWord::ticks, low_product(c, speed, ticks) >> 8);
    anim.track(c).write(TrackLong::frame, rd_long(c, rd_long(c, args + 0x10)));
    const auto table = rd_long(c, args + 0x30);
    const auto fighter = fighter_word(c, held, FighterWord::character);
    const auto index = rd_word(c, args + 0x50);
    const auto row = rd_long(c, table + 32 * fighter) + low_product(c, 0x50, index);
    const auto held_frame = rd_long(c, rd_long(c, row));
    fighter_track(c, held, FighterTrack::main).write(TrackLong::frame, held_frame);
    const auto holder_frame = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackLong::frame);
    const auto holder_offsets = measure_image<get_mpart_offsets>(c, holder_frame);
    const auto held_offsets = measure_image<get_mpart_offsets>(c, held_frame);
    const auto holder_width = measure_image<get_mpart_xsize>(c, holder_frame);
    const auto held_width = measure_image<get_mpart_xsize>(c, held_frame);

    const auto y = rd_word(c, row + 0x30) - static_cast<uint32_t>(s32(held_offsets) >> 16) +
                   static_cast<uint32_t>(s32(holder_offsets) >> 16);
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::y, y);
    const auto facing = fighter_word(c, anim.wrestler, FighterWord::facing);
    const auto holder_control = rd_word(c, anim.wrestler + P::OBJ_CONTROL);
    const auto mirrored_bit = holder_control & D::M_FLIPH ? G::MOVE_RIGHT_BIT : G::MOVE_LEFT_BIT;
    const bool aligned = !(facing & (1u << mirrored_bit));
    const auto flip = rd_word(c, row + 0x40);
    auto held_x = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(held_offsets)));
    if (aligned != (flip != 0)) held_x = held_width - held_x;
    auto x = rd_word(c, row + 0x20) + held_x - (holder_offsets & 0xffffu);
    c->c = aligned;
    if (!aligned) x = gsp_sub(c, 0, x, 0);
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::x, x);
    const auto control = linked_image_control(c, held, facing, flip != 0);
    wr_word(c, held + P::OBJ_CONTROL, control);

    // This command returns from the animation immediately, so its scratch results are visible.
    r[A0] = flip;
    r[A1] = x;
    r[A2] = held_x;
    r[A3] = control;
    r[A5] = row;
    r[A6] = holder_width;
    r[A7] = held_width;
    r[A8] = holder_offsets;
    r[A9] = held_offsets;
    r[A14] = facing;
    set_result_flags(c, flip);
    if (flip) c->z = control == 0;
    return false;
}

// 101 (code, process id, three words): a process started there (GETPRC; A8: the words, A11: this wrestler).
bool spawn_animation_child(gsp_t *c, AnimationCursor &anim, uint32_t owner,
                           uint32_t arguments, uint32_t id, uint32_t wake)
{
    // A diagnostic can stop here. The saved script PC must already follow the operands.
    anim.track(c).write(TrackLong::cursor, anim.pc);
    c->r[A4] = arguments;
    return create_animation_child(c, {anim.wrestler, anim.slot, owner, arguments, id, wake}, anim.callback_slots);
}

bool ani_createproc(gsp_t *c, AnimationCursor &anim)
{
    const auto wake = anim.addr(c);
    const auto id = anim.word(c);
    const auto arguments = anim.pc;
    anim.pc += 3 * 16;
    c->r[A14] = anim.pc;
    return spawn_animation_child(c, anim, anim.wrestler, arguments, id, wake);
}
// 114: one more in the combo (at 8: "he's just gone berserk"); its victim held still 30 ticks.
bool ani_inc_combo_count(gsp_t *c, AnimationCursor &anim)
{
    const auto address = anim.wrestler + P::COMBO_COUNT;
    const auto count = rd_word(c, address) + 1;
    wr_word(c, address, count);
    if (count == 8) {
        set_animation_effect_context(c, anim);
        if (!call_animation_effect<add_voice_if_silent>(c, anim, {{A0, S::HES_JUST_GONE_BERSERK}}))
            return false;
    }

    const auto victim = rd_long(c, anim.wrestler + P::WHOIHIT);
    if (victim) wr_word(c, victim + P::IMMOBILIZE_TIME, 30);
    return true;
}
// 18 (x and y offset, z offset): where the one held is.
bool ani_attachz(gsp_t *c, AnimationCursor &anim)
{
    set_grapple_xy(c, anim.wrestler, false, anim.addr(c));
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::z, anim.unsigned_word(c));
    return true;
}
// 68: the animation waits for its hit (MODE_WAITHITOPP).
bool ani_waithitopp(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = anim.wrestler + P::ANIMODE;
    wr_word(c, mode, read_raw(c, mode, 16) | N::MODE_WAITHITOPP);
    return true;
}
// 110 (x, y, z velocities): the one held (or else the one hit) thrown: y as is, x and z by our facing.
bool ani_setoppvels(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 3 * 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    auto opponent = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, opponent) != anim.wrestler)
        opponent = rd_long(c, anim.wrestler + P::WHOIHIT);
    wr_long(c, opponent + P::OBJ_YVEL, rd_long(c, args + 32));
    const auto x = rd_long(c, args);
    const auto facing = read_raw(c, anim.wrestler + P::FACING_DIR, 16);
    wr_long(c, opponent + P::OBJ_XVEL, facing & G::MOVE_RIGHT ? x : 0u - x);
    const auto z = rd_long(c, args + 64);
    wr_long(c, opponent + P::OBJ_ZVEL, facing & G::MOVE_DOWN ? z : 0u - z);
    return true;
}
// Recognize the table operands still encoded in the original animation streams.
uint32_t animation_table_script(gsp_t *c, uint32_t table, uint32_t wrestler)
{
    if (table == A.fall_impact_table) return impact_animation(wrestler, ImpactAnimation::fall_back);
    if (table == A.ground_impact_table) return impact_animation(wrestler, ImpactAnimation::hit_on_ground);
    return rd_long(c, table + 32 * wrestler);
}

// 64 (table per wrestler): the one held (linked both ways) starts its script from the table (change_anim1a).
bool ani_slaveanim(gsp_t *c, AnimationCursor &anim)
{
    const auto table = anim.addr(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    c->r[A2] = held;
    c->r[A5] = table;
    if (grapple_partner(c, held) != anim.wrestler) return true;

    const auto wrestler = fighter_word(c, held, FighterWord::character);
    const auto script = animation_table_script(c, table, wrestler);
    c->r[A5] = table + 32 * wrestler;
    if (!script) return true;
    hit(p_slave);
    set_animation_effect_context(c, anim);
    const AnimationEffectDepth depth(c, anim);
    const Frame saved_slot(c), saved_owner(c);
    c->r[A0] = script;
    c->r[A13] = held;
    const bool ok = start_fighter_animation(c, held, script, AnimationStart::restart);
    c->r[A13] = anim.wrestler;
    return ok;
}
// 54: no dizziness stars.
bool ani_clr_stars(gsp_t *c, AnimationCursor &anim)
{
    wr_word(c, anim.wrestler + P::STARS_FLAG, 0);
    return true;
}
// 58: no hit landed (MODE_STATUS off).
bool ani_clr_status(gsp_t *c, AnimationCursor &anim)
{
    const auto mode = anim.wrestler + P::ANIMODE;
    wr_word(c, mode, read_raw(c, mode, 16) & ~N::MODE_STATUS);
    return true;
}
// 125: on the ground.
bool ani_ground(gsp_t *c, AnimationCursor &anim)
{
    const auto floor = read_raw(c, anim.wrestler + P::GROUND_Y, 16);
    wr_word(c, anim.wrestler + P::OBJ_YPOSINT, floor);
    return true;
}
// 128: not climbing through the ropes; safe a tick.
bool ani_clear_climb(gsp_t *c, AnimationCursor &anim)
{
    wr_word(c, anim.wrestler + P::CLIMBING_THRU, 0);
    wr_word(c, anim.wrestler + P::SAFE_TIME, 1);
    return true;
}
// 104 (ticks): safe from hits so long.
bool ani_safe_time(gsp_t *c, AnimationCursor &anim)
{
    wr_word(c, anim.wrestler + P::SAFE_TIME, anim.unsigned_word(c));
    return true;
}

// 50 (facing): faces that way (left and right swapped when the image is flipped).
bool ani_face(gsp_t *c, AnimationCursor &anim)
{
    const auto facing = anim.unsigned_word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    set_fighter_word(c, anim.wrestler, FighterWord::facing, facing_for_image(c, anim.wrestler, facing));
    return true;
}
// 49 (field): MODE_STATUS set if that word of the wrestler's is not 0, cleared if it is.
bool ani_checkword(gsp_t *c, AnimationCursor &anim)
{
    const auto offset = static_cast<int16_t>(anim.unsigned_word(c));
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const bool set = read_raw(c, anim.wrestler + offset, 16) != 0;
    const auto mode = anim.wrestler + P::ANIMODE;
    const auto value = read_raw(c, mode, 16);
    wr_word(c, mode, set ? value | N::MODE_STATUS : value & ~N::MODE_STATUS);
    return true;
}
// 51 (field, value): a word of the wrestler's.
bool ani_setword(gsp_t *c, AnimationCursor &anim)
{
    const auto offset = static_cast<int16_t>(anim.unsigned_word(c));
    wr_word(c, anim.wrestler + offset, anim.unsigned_word(c));
    return true;
}
// 72 (script): there if the last hit was not blocked.
bool ani_ifnohitblock(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_word(c, anim, P::HITBLOCKER, 0xffffu, false);
}
// 80 / 81 (mode bits): bits of the held one's animation mode set / cleared (if anyone is held, holding anyone).
bool opp_mode(gsp_t *c, AnimationCursor &anim, bool set)
{
    const auto args = anim.pc;
    anim.pc += 16;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (!held || !grapple_partner(c, held)) return true;
    const auto address = held + P::ANIMODE;
    const auto mode = read_raw(c, address, 16);
    const auto mask = read_raw(c, args, 16);
    wr_word(c, address, set ? mode | mask : mode & ~mask);
    return true;
}
bool ani_setoppmode(gsp_t *c, AnimationCursor &anim) { return opp_mode(c, anim, true); }
bool ani_clroppmode(gsp_t *c, AnimationCursor &anim) { return opp_mode(c, anim, false); }
// 106: the held one's image flips (linked both ways).
bool ani_xflip_opp(gsp_t *c, AnimationCursor &anim)
{
    const auto held = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, held) == anim.wrestler) flip_image(c, held);
    return true;
}
// 108 (ticks): the one hit held still so long, stopped (not when we are dizzy, nor if he blocks).
bool ani_immobilize(gsp_t *c, AnimationCursor &anim)
{
    const auto ticks = anim.unsigned_word(c);
    if (read_raw(c, anim.wrestler + P::PLYR_DIZZY, 16)) return true;
    const auto victim = rd_long(c, anim.wrestler + P::WHOIHIT);
    if (read_raw(c, victim + P::PLYRMODE, 16) == P::MODE_BLOCK) return true;

    hit(p_immobilize);
    wr_word(c, victim + P::IMMOBILIZE_TIME, ticks);
    for (uint32_t velocity : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL})
        wr_long(c, victim + velocity, 0);
    return true;
}
// 88 (button count field, count, script): there if that button was pressed so many times or more.
bool ani_if_butcount_ge(gsp_t *c, AnimationCursor &anim)
{
    return branch_on_button_count(c, anim, false);
}
// 70 (mode, script): there if the opponent is in that mode (a negative one, ~mode: if he is not).
bool ani_ifoppmode(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 48;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto closest = static_cast<int16_t>(fighter_target_slot_bits(c, anim.wrestler));
    const auto opponent = wrestler_at_slot(c, A.process_ptrs + 32 * closest);
    const auto current = static_cast<int16_t>(read_raw(c, opponent + P::PLYRMODE, 16));
    const auto requested = static_cast<int16_t>(read_raw(c, args, 16));
    const bool branch = requested < 0 ? current != ~requested : current == requested;
    if (branch) anim.pc = rd_long(c, args + 16);
    return true;
}
// 57 (where): dizziness stars (create_dizzy_proc; A10 kept on the stack meanwhile).
bool ani_start_dizzy(gsp_t *c, AnimationCursor &anim)
{
    const auto where = anim.word(c);
    return call_animation_track_effect<create_dizzy_process>(c, anim, where);
}

// 115: the combo is over - or, none running, one starts: the victim (the one held, or the one hit) gets no getup
// meter for 10 s, can't move (80 ticks, at a start; else no longer) and can't be comboed again for a while.
// Both missing-victim paths issue LOCKUP before applying the victim fields.
bool ani_clear_combo_count(gsp_t *c, AnimationCursor &anim)
{
    const auto count = anim.wrestler + P::COMBO_COUNT;
    const bool start = read_raw(c, count, 16) == 0;
    wr_word(c, count, 0);
    auto victim = held_or_hit(c, anim.wrestler);
    if (!victim) {
        const AnimationEffectDepth depth(c, anim);
        prepare_legacy_command_state(c, anim, 115);
        c->r[A0] = 0;
        set_result_flags(c, 0);
        const auto resume = start ? A.combo_start_resume : A.combo_end_resume;
        if (!try_complete_lockup(c, A.lockup, resume) && !run_legacy_lockup(c, resume)) return false;
        victim = c->r[A0];
    }
    if (start) {
        hit(p_combo_start);
        wr_word(c, victim + P::IMMOBILIZE_TIME, 80);
        wr_word(c, victim + P::ANTI_COMBO_TIME, read_raw(c, A.pcnt, 16));
    } else {
        wr_word(c, victim + P::IMMOBILIZE_TIME, 0);
    }
    set_fighter_word(c, victim, FighterWord::getup_time, 0);
    wr_word(c, victim + P::DELAY_METER, 10 * 60);
    c->r[A0] = victim;
    c->r[A14] = 10 * 60;
    return true;
}
// 14 (attack mode, x offset and y offset, z offset and width, height and depth): an attack with a z box of its own.
bool ani_attack_on_z(gsp_t *c, AnimationCursor &anim)
{
    const auto wrestler = anim.wrestler;
    set_fighter_word(c, wrestler, FighterWord::hit_blocker, 0);
    set_fighter_grapple_offset(c, wrestler, GrappleOffset::z, 0);
    begin_attack_box(c, wrestler);
    set_fighter_word(c, wrestler, FighterWord::attack_mode, anim.unsigned_word(c));
    wr_long(c, wrestler + P::OBJ_ATTXOFF, anim.addr(c));
    wr_long(c, wrestler + P::OBJ_ATTZOFF, anim.addr(c));
    wr_long(c, wrestler + P::OBJ_ATTHEIGHT, anim.addr(c));
    return true;
}
// 41 (rope, action): the near side's ropes (right or left of the ring's middle) set_rope_z.
bool ani_rope_z(gsp_t *c, AnimationCursor &anim)
{
    auto process = rd_long(c, A.right_rproc);
    const auto x = rd_long(c, anim.wrestler + P::OBJ_XPOS);
    if (s32(x) <= s32(R::RING_X_CENTER << 16)) process = rd_long(c, A.left_rproc);
    const auto index = anim.word(c);
    const auto action = anim.word(c);
    set_animation_effect_context(c, anim);
    c->r[A14] = x;
    return set_rope_depth(c, process, index, action, anim.callback_slots);
}
// 98 (count): the repeat count (negative: a random one up to it).
bool ani_set_rptcount(gsp_t *c, AnimationCursor &anim)
{
    const auto count = static_cast<int16_t>(anim.unsigned_word(c));
    if (count < 0) {
        // The game RNG includes the stack address in its seed.
        const AnimationEffectDepth depth(c, anim);
        const auto random_count = draw_zero_to(c, static_cast<uint32_t>(-count));
        wr_word(c, anim.wrestler + P::RPT_COUNT, random_count);
    } else {
        wr_word(c, anim.wrestler + P::RPT_COUNT, count);
    }
    return true;
}
// 99: the repeat count down to 0.
bool ani_dec_rptcount(gsp_t *c, AnimationCursor &anim)
{
    const auto address = anim.wrestler + P::RPT_COUNT;
    const auto count = read_raw(c, address, 16);
    wr_word(c, address, count ? count - 1 : 0);
    return true;
}
// 90 / 91 (script): there if the repeat count is not 0 / is 0.
bool if_rptcount(gsp_t *c, AnimationCursor &anim, bool want)
{
    const auto args = anim.pc;
    anim.pc += 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    if ((read_raw(c, anim.wrestler + P::RPT_COUNT, 16) != 0) == want) anim.pc = rd_long(c, args);
    return true;
}
bool ani_if_rptcount(gsp_t *c, AnimationCursor &anim)
{
    return if_rptcount(c, anim, true);
}
bool ani_ifnot_rptcount(gsp_t *c, AnimationCursor &anim)
{
    return if_rptcount(c, anim, false);
}
// 113: linked both ways to the one hit.
bool ani_set_attach(gsp_t *c, AnimationCursor &anim)
{
    const auto victim = rd_long(c, anim.wrestler + P::WHOIHIT);
    set_grapple_partner(c, anim.wrestler, victim);
    set_grapple_partner(c, victim, anim.wrestler);
    return true;
}
// 13 (y speed): bounces up.
bool ani_bounce(gsp_t *c, AnimationCursor &anim)
{
    wr_long(c, anim.wrestler + P::OBJ_YVEL, anim.unsigned_word(c) << 16);
    return true;
}

// 55 (strength): all four ropes bounce (rope_command ROPE_BOUNCEUD) with a sound - in the ring, unless the game is
// cutting back (reduce_bog).
bool ani_shakeall(gsp_t *c, AnimationCursor &anim)
{
    const auto strength = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    c->r[A1] = G::ROPE_BOUNCEUD;
    c->r[A2] = strength;
    const auto outside = fighter_word(c, anim.wrestler, FighterWord::ring_level);
    const auto skip = outside ? outside : rd_word(c, A.reduce_bog);
    c->r[A14] = skip;
    if (skip) return true;

    hit(p_shakeall);
    set_animation_effect_context(c, anim);
    for (uint32_t rope : {G::ROPE_BACK, G::ROPE_LEFT, G::ROPE_RIGHT, G::ROPE_FRONT}) {
        if (!send_rope_command(c, {rope, G::ROPE_BOUNCEUD, strength & 3, std::nullopt}, anim.callback_slots))
            return false;
    }
    return call_animation_effect<play_sound_effect>(c, anim, {{A0, 0x3C}});
}
uint32_t near_side_rope(uint32_t x)
{
    return s32(x) > s32(R::RING_X_CENTER) ? G::ROPE_RIGHT : G::ROPE_LEFT;
}

// 35 / 37: bounce or bend the near rope at the wrestler's Z. Negative strength releases it.
bool side_rope(gsp_t *c, AnimationCursor &anim, uint32_t action, uint32_t action_released, bool sound)
{
    const auto x = rd_word(c, anim.wrestler + P::OBJ_XPOSINT);
    const auto z = rd_long(c, anim.wrestler + P::OBJ_ZPOS);
    const auto strength = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);

    set_animation_effect_context(c, anim);
    c->r[A14] = x;
    const auto operation = s32(strength) < 0 ? action_released : action;
    if (!send_rope_command(c, {near_side_rope(x), operation, strength, z}, anim.callback_slots))
        return false;
    return !sound || call_animation_effect<play_sound_effect>(c, anim, {{A0, 0x3C}, {A3, z}});
}
bool ani_bouncerope(gsp_t *c, AnimationCursor &anim)
{
    return side_rope(c, anim, G::ROPE_SIDES, G::ROPE_SIDESR, true);
}
bool ani_bendrope(gsp_t *c, AnimationCursor &anim)
{
    return side_rope(c, anim, G::ROPE_DOWNS, G::ROPE_DOWNSR, false);
}
// 122 (name): the move's name on the screen (MOVE_NAME_ANNC; A8: this wrestler, its PA10: the name).
bool ani_draw_name(gsp_t *c, AnimationCursor &anim)
{
    set_animation_effect_context(c, anim);
    if (!call_animation_effect<create_process>(c, anim, {{A1, G::MESSAGE_PID}, {A7, A.move_name_annc},
                                                        {A8, anim.wrestler}}))
        return false;
    const auto name = anim.word(c);
    c->r[A14] = name;
    wr_long(c, c->r[A0] + M::PA10, name);
    return true;
}
// 127 (y, negative: kept): the scroll follows the wrestler's SCROLL_Y (M_SCROLL_CTRL).
bool ani_scroll_ctrl(gsp_t *c, AnimationCursor &anim)
{
    anim.track(c).write(TrackLong::cursor, anim.pc + 16);
    const auto scroll = static_cast<int16_t>(anim.unsigned_word(c));
    if (scroll >= 0) wr_word(c, anim.wrestler + P::SCROLL_Y, static_cast<uint16_t>(scroll));
    const auto status = anim.wrestler + P::STATUS_FLAGS;
    wr_word(c, status, read_raw(c, status, 16) | P::M_SCROLL_CTRL);
    return true;
}
// 123: the wrestlers may leave the screen for 80 ticks (allow_offscrn).
bool ani_set_idiot(gsp_t *c, AnimationCursor &)
{
    wr_word(c, A.allow_offscrn, 80);
    return true;
}
// 102 (target, target, mode): which part of the opponent to aim at - of the two, the higher or the lower, by whether
// he lies with his head or his feet to us and whether the closest or the farthest is wanted.
bool ani_target(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 48;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto closest_num = fighter_target(c, anim.wrestler, TargetField::slot);
    const auto target = wrestler_at_slot(c, A.process_ptrs + 32 * closest_num);
    const auto facing_difference = rd_word(c, anim.wrestler + P::OBJ_CONTROL) ^ rd_word(c, target + P::OBJ_CONTROL);
    const bool head = facing_difference & D::M_FLIPH;
    const bool closest = rd_word(c, args + 32) == N::ATM_CLOSEST;
    const auto first = rd_word(c, args), second = rd_word(c, args + 16);
    const bool highest = head != closest;
    const auto area = (highest ? s32(first) < s32(second) : s32(first) > s32(second)) ? second : first;
    set_animation_effect_context(c, anim);
    c->r[A11] = target;
    c->r[A0] = area;
    set_target_offsets(c);
    tgt_ground(c);
    return true;
}
// 109 (table per wrestler): the held one's image flips if the table says so for him.
bool ani_xflip_tbl(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, held) != anim.wrestler) return true;
    const auto fighter = static_cast<int16_t>(read_raw(c, held + P::WRESTLERNUM, 16));
    const auto table = rd_long(c, args);
    if (read_raw(c, table + 16 * fighter, 16)) flip_image(c, held);
    return true;
}
// 105 (mode): the held one's mode (not a dead one's).
bool ani_setopp_plyrmode(gsp_t *c, AnimationCursor &anim)
{
    const auto requested = anim.unsigned_word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, held) == anim.wrestler &&
        read_raw(c, held + P::PLYRMODE, 16) != P::MODE_DEAD)
        set_fighter_word(c, held, FighterWord::mode, requested);
    return true;
}
// 9 (x and y offset): where the one held is.
bool ani_attach(gsp_t *c, AnimationCursor &anim)
{
    set_grapple_xy(c, anim.wrestler, false, anim.addr(c));
    return true;
}
// 28 (ticks): the frame holds so long.
bool ani_pause(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 28);
    const auto ticks = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    anim.track(c).write(TrackWord::ticks, ticks);
    c->r[A4] = anim.pc;
    c->r[A14] = ticks;
    set_result_flags(c, ticks);
    return false;
}
// 42: the frame holds (a pinned wrestler wakes the announcer waiting for the pin) - until a side has won two rounds:
// then ANI_DETACH.
bool ani_loop(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 42);
    auto &r = c->r;
    for (const auto score : {A.p1rounds, A.p2rounds}) {
        const auto rounds = rd_word(c, score);
        r[A0] = rounds;
        if (gsp_sub(c, rounds, 2, 0)) continue;
        const auto detached = detach_wrestler(c, anim.wrestler);
        r[A1] = detached.held;
        if (detached.held) {
            r[A0] = 0;
            r[A2] = detached.backlink;
            if (detached.backlink == anim.wrestler)
                r[A14] = c->fe[0] ? gsp_sext(detached.mode, c->fs[0]) : detached.mode;
        }
        return true;
    }

    const auto status = rd_word(c, anim.wrestler + P::STATUS_FLAGS);
    r[A14] = status;
    set_result_flags(c, status);
    const bool pinned = status & (1u << P::B_PINNED);
    c->z = !pinned;
    if (pinned) {
        const AnimationEffectDepth depth(c, anim);
        const Frame search(c);
        const auto announcer = find_other_process(c, G::ANNC_PID, ~0u);
        // The shipped JRNZ skips the wake test when EXISTP returns a process.
        if (!announcer) {
            const auto wake = process_wake_address(c, announcer);
            r[A14] = wake;
            if (!gsp_sub(c, wake, A.arw_bwait, 0)) {
                hit(p_loop_wake);
                set_process_ticks(c, announcer, r[A14] = 1);
            }
        }
    }
    return wait_one_tick(c, anim);
}

// Debris (react_debris, a process: A8 its five words, A11 the wrestler) - not in the ring, nor with debris off or the
// game cutting back.
bool animation_debris(gsp_t *c, AnimationCursor &anim, bool attached)
{
    const auto arguments = anim.pc;
    anim.pc += 5 * 16;
    auto &r = c->r;
    r[A14] = anim.pc;
    const auto owner = attached ? grapple_partner(c, anim.wrestler) : anim.wrestler;
    r[A11] = owner;
    if (attached && (!owner || (r[A14] = grapple_partner(c, owner)) != anim.wrestler)) return true;

    r[A14] = rd_word(c, A.reduce_bog);
    r[A1] = rd_word(c, A.no_debris) | r[A14];
    if (r[A1]) return true;
    r[A1] = fighter_word(c, anim.wrestler, FighterWord::ring_level);
    if (r[A1]) return true;
    hit(p_debris);
    return spawn_animation_child(c, anim, owner, arguments, 0, A.react_debris);
}

// 94 scatters debris from the active wrestler. 93 uses the wrestler held by that process.
bool ani_debris(gsp_t *c, AnimationCursor &anim) { return animation_debris(c, anim, false); }
bool ani_debrisat(gsp_t *c, AnimationCursor &anim) { return animation_debris(c, anim, true); }
// 100 (palette, rate, lifespan; or 0: off): a trail of ghost images (the shadow_gen process: A8 the arguments, A11 the
// wrestler; one already there takes them over) - not while the game cuts back.
bool ani_shadowtrail(gsp_t *c, AnimationCursor &anim)
{
    const auto trail = anim.wrestler + P::SHADTRAIL_PROC;
    const auto args = anim.pc;
    const auto enabled = read_raw(c, args, 16) != 0;
    anim.pc += enabled ? 64 : 16;
    anim.track(c).write(TrackLong::cursor, anim.pc);

    if (!enabled) {
        const auto process = rd_long(c, trail);
        if (!process) return true;
        set_animation_effect_context(c, anim);
        if (!call_animation_effect<remove_process>(c, anim, {{A0, process}})) return false;
        wr_long(c, trail, 0);
        return true;
    }

    const auto reduced = rd_word(c, A.reduce_bog);
    c->r[A14] = reduced;
    if (reduced) return true;
    hit(p_shadowtrail);
    const auto process = rd_long(c, trail);
    const auto id = fighter_word(c, anim.wrestler, FighterWord::roster_slot) | G::SHADGEN_PID;
    c->r[A4] = args;
    if (!process) {
        const AnimationChild child{anim.wrestler, anim.slot, anim.wrestler, args, id, A.shadow_gen};
        if (!create_animation_child(c, child, anim.callback_slots)) return false;
        wr_long(c, trail, c->r[A0]);
        return true;
    }

    const AnimationEffectDepth depth(c, anim);
    c->r[A10] = anim.slot;
    c->r[A13] = anim.wrestler;
    save_register(c, anim.slot);
    if (!call_cpp<transfer_process>(c, {{A0, process}, {A1, id}, {A7, A.shadow_gen},
                                        {A8, args}, {A11, anim.wrestler}}))
        return false;
    c->r[A10] = restore_register(c);
    return true;
}
// 84: lying on the mat until it can get up - then rolls (do_roll; Z: up, the script goes on) - or it is dead: a human
// stays dead (xxx_dead_anim); a drone dead in the final match or the rumble (the humans get some life: 8 / 4) comes
// back as the next one of the final's line-up (FINAL_PTR; a zombie at first), else stays dead.
bool ani_waitroll(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 84);
    auto &r = c->r;
    const auto wrestler = anim.wrestler;
    enum { Zombie, Dead, Repeat, Roll } to;
    const auto status = rd_word(c, wrestler + P::STATUS_FLAGS);
    r[A14] = status;
    if (status & P::M_ZOMBIE) {
        to = Zombie;
    } else {
        const auto mode = fighter_word(c, wrestler, FighterWord::mode);
        r[A14] = mode;
        gsp_sub(c, mode, P::MODE_DEAD, 0);
        if (mode == P::MODE_DEAD) {
            to = Dead;
        } else {
            const auto will_die = rd_word(c, wrestler + P::I_WILL_DIE);
            r[A14] = will_die;
            set_result_flags(c, will_die);
            const auto immobilized = rd_word(c, wrestler + P::IMMOBILIZE_TIME);
            if (will_die) {
                r[A14] = immobilized;
                set_result_flags(c, immobilized);
                if (immobilized) {
                    to = Repeat;
                } else {
                    hit(p_roll_dies);
                    wr_word(c, wrestler + P::IMMOBILIZE_TIME, 0);
                    wr_word(c, wrestler + P::I_WILL_DIE, 0);
                    set_fighter_word(c, wrestler, FighterWord::mode, P::MODE_DEAD);
                    if (!call_animation_effect<clear_wrestler_lifebar>(c, anim)) return false;
                    to = Dead;
                }
            } else {
                set_fighter_word(c, wrestler, FighterWord::mode, P::MODE_ONGROUND);
                r[A14] = P::MODE_ONGROUND;
                const auto wait = immobilized ? immobilized : fighter_word(c, wrestler, FighterWord::getup_time);
                r[A0] = wait;
                set_result_flags(c, wait);
                to = wait ? Repeat : Roll;
            }
        }
    }
    if (to == Dead) {
        hit(p_roll_dead);
        bool comes_back = false;
        const auto type = fighter_word(c, wrestler, FighterWord::control_type);
        r[A14] = type;
        // The AI teammate is a drone on the players' side: he runs the standard defeat animation and
        // stays down instead of taking the next opponent from the queue.
        const bool ally_drone = coop_cpu_teammate &&
            fighter_word(c, wrestler, FighterWord::team) == P::PSIDE_PLYR1;
        if (type != P::PTYPE_PLAYER && !ally_drone) {
            if (eight_on_one(c)) {  // the final match: the human gets 8 unless dead
                const auto player = rd_word(c, A.pstatus) - 1;
                const auto human = wrestler_at_slot(c, A.process_ptrs + 32 * player);
                const auto mode = fighter_word(c, human, FighterWord::mode);
                r[A0] = human;
                r[A1] = player;
                r[A14] = mode;
                if (mode != P::MODE_DEAD &&
                    !call_animation_effect<adjust_health>(c, anim, {{A0, 8}}))
                    return false;
                comes_back = true;
            } else {
                const auto rumble = rd_word(c, A.royal_rumble);
                r[A14] = rumble;
                if (rumble) {  // the rumble: the human team gets 4
                    if (!call_animation_effect<adjust_health>(c, anim, {{A0, 4}, {A1, 0}})) return false;
                    comes_back = true;
                }
            }
        }
        if (comes_back) {
            const auto line_up = rd_long(c, A.final_ptr);
            const auto next = static_cast<int8_t>(read_raw(c, line_up, 8));
            r[A0] = line_up;
            r[A1] = static_cast<uint32_t>(next);
            if (next >= 0) {
                hit(p_roll_next);
                wr_long(c, A.final_ptr, line_up + 8);
                const auto incoming = next == 7 ? 8u : static_cast<uint32_t>(next);
                r[A0] = line_up + 8;
                r[A1] = incoming;
                wr_word(c, wrestler + P::NEW_WRESTLERNUM, incoming);
                wr_word(c, wrestler + P::STATUS_FLAGS, rd_word(c, wrestler + P::STATUS_FLAGS) | P::M_ZOMBIE);
                wr_word(c, wrestler + P::ZOMBIE_TIME, 0);
                r[A14] = 0;
                if (!call_animation_effect<kill_special_moves>(c, anim)) return false;
                const auto z = s32(rd_word(c, wrestler + P::OBJ_ZPOSINT));
                auto new_z = z;
                if (z <= s32(R::RING_TOP + 7)) new_z += 7;
                else if (z > s32(R::RING_BOT - 7)) new_z -= 7;
                if (new_z != z) wr_word(c, wrestler + P::OBJ_ZPOSINT, static_cast<uint32_t>(new_z));
                r[A14] = static_cast<uint32_t>(new_z);
                to = Zombie;
            }
        }
        if (to == Dead) {  // stays dead
            anim.pc = A.xxx_dead_anim;
            r[A14] = anim.pc;
            anim.track(c).write(TrackLong::script, anim.pc);
            return true;
        }
    }
    if (to == Zombie) {  // a zombie pushes up
        drone_state(c, wrestler).set(DroneWord::stick, G::J_UP);
        wr_word(c, wrestler + P::STICK_VAL_CUR, G::J_UP);
        r[A14] = G::J_UP;
        to = Roll;
    }
    if (to == Roll) {
        wr_word(c, wrestler + P::STARS_FLAG, 0);
        r[A0] = 0;
        c->z = 1;
        const Frame frame(c);
        if (do_roll(c)) {
            hit(p_roll_up);
            return true;
        }
    }
    set_fighter_word(c, wrestler, FighterWord::z_bound, 0);
    c->z = 1;
    return wait_one_tick(c, anim);
}

// The attached image's new frame (A0: its multi-image) - its last one kept.
void attach_image(gsp_t *c, uint32_t wrestler, uint32_t image)
{
    const auto frame = wrestler + P::ATTIMG_CUR_FRAME;
    wr_long(c, wrestler + P::ATTIMG_LAST_FRAME, rd_long(c, frame));
    wr_long(c, frame, rd_long(c, image));
}
// 69 (image or 0, z offset): an image attached to the wrestler (or none), no x/y offset.
bool ani_attchimage(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 48;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    set_grapple_xy(c, anim.wrestler, true, 0);
    const auto image = rd_long(c, args);
    if (image) {
        set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::image_z, read_raw(c, args + 32, 16));
        attach_image(c, anim.wrestler, image);
    } else {
        wr_long(c, anim.wrestler + P::ATTIMG_CUR_FRAME, 0);
    }
    return true;
}
// 124 (image, x, y, z offsets): an image attached at an offset.
bool ani_attchimage2(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    set_grapple_xy(c, anim.wrestler, true, rd_long(c, args + 32));
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::image_z, read_raw(c, args + 64, 16));
    attach_image(c, anim.wrestler, rd_long(c, args));
    anim.pc += 80;
    return true;
}
bool award_damage_bonus(gsp_t *c, const AnimationCursor &anim, uint32_t victim, uint32_t damage)
{
    if (s32(damage) > -2) return true;
    const auto wrestler = anim.wrestler;
    const Frame saved_damage(c);
    const auto risk = rd_word(c, wrestler + P::RISK);
    c->r[A1] = risk;
    if (risk) {
        if (risk & 0x8000u) {
            hit(p_dmg_risk);
            const auto a8 = c->r[A8];
            const Frame bonus_damage(c), bonus_owner(c), bonus_track(c);
            c->r[A8] = wrestler;
            c->r[A10] = ~0u;
            c->r[A14] = 4;
            wr_word(c, A.dam_mult, 4);
            const bool ok = create(c, 0, A.bonus_mess);
            c->r[A8] = a8;
            c->r[A10] = anim.slot;
            if (!ok) return false;
        }
        wr_word(c, wrestler + P::RISK, 0);
        c->r[A1] = 0;
    } else {
        const auto any_hits = rd_word(c, A.any_hits);
        const auto mode = any_hits ? 0 : fighter_word(c, victim, FighterWord::mode);
        c->r[A14] = any_hits ? any_hits : mode;
        if (any_hits || mode == P::MODE_BLOCK) return true;
        hit(p_dmg_first);
        {
            const Frame award_damage(c), award_track(c);
            const bool ok = call_cpp<add_round_icons>(c, {{A0, wrestler}, {A10, G::FIRST_HIT_AWD}});
            c->r[A0] = damage;
            c->r[A10] = anim.slot;
            if (!ok) return false;
        }
        {
            const Frame message_track(c);
            c->r[A10] = wrestler;
            const bool ok = create(c, G::MESSAGE_PID, A.firstatt_mess);
            c->r[A10] = anim.slot;
            if (!ok) return false;
        }
        wr_word(c, A.dam_mult, 2);
    }
    c->r[A14] = 1;
    wr_word(c, A.any_hits, 1);
    return true;
}

// 66 (damage, reduced damage): the one held (or hit) is hurt - the reduced damage if he was hurt within 30 ticks, a
// special move's damage if one is pending (NEXT_DAMAGE, in time). A real hit (2 or more) may be multiplied: a taunt's
// high risk bonus (x4, BONUS_MESS) or the match's first hit (x2: an award, FIRSTATT_MESS - not on a block).
bool ani_damageopp(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    set_animation_effect_context(c, anim);
    anim.pc += 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto victim = held_or_hit(c, anim.wrestler);
    auto amount = rd_word(c, args);
    const auto last = rd_word(c, victim + P::LAST_DAMAGE);
    if (last) {
        const auto elapsed = rd_word(c, A.pcnt) - last;
        c->r[A1] = elapsed;
        if (s32(elapsed) <= 30) amount = rd_word(c, args + 16);
    }
    const auto special = rd_word(c, anim.wrestler + P::NEXT_DAMAGE);
    c->r[A14] = special;
    if (special) {
        const auto deadline = rd_long(c, anim.wrestler + P::SPECIAL_DAMAGE_TIME);
        const auto now = rd_long(c, A.pcnt);
        c->r[A14] = deadline;
        c->r[A1] = now;
        if (s32(now) <= s32(deadline)) amount = special;
    }

    const auto damage = 0u - amount;
    c->r[A2] = victim;
    c->r[A0] = damage;
    const AnimationEffectDepth depth(c, anim);
    if (!award_damage_bonus(c, anim, victim, damage)) return false;
    const auto player = fighter_word(c, victim, FighterWord::roster_slot);
    const Frame saved_track(c), saved_owner(c);
    const bool ok = apply_strike_health(c, player, anim.wrestler, s32(damage));
    c->r[A10] = anim.slot;
    c->r[A13] = anim.wrestler;
    return ok;
}

// 74 / 75 (mode: whose and which rope - in front, behind, the nearer; distance; script): there if that wrestler (us
// or the opponent) is within the distance of that rope (74) / is not (75). Not in the ring: never. A11 counts as the
// original's (0 / 1 in, decremented on the way).
bool if_rope(gsp_t *c, AnimationCursor &anim, bool branch_if_close)
{
    const auto args = anim.pc;
    anim.pc += 64;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    c->r[A11] = branch_if_close ? 0 : 1;
    c->r[A14] = anim.pc;
    if (fighter_word(c, anim.wrestler, FighterWord::ring_level)) return true;

    const auto mode = read_raw(c, args, 16);
    const auto tested = mode >> 8
        ? wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, anim.wrestler, TargetField::slot))
        : anim.wrestler;
    const auto x = rd_word(c, tested + P::OBJ_XPOSINT);
    const auto side = mode & 0xff;
    bool right = s32(x) > s32(R::RING_X_CENTER);
    if (side < 2) {
        const auto facing = fighter_word(c, tested, FighterWord::facing);
        right = (facing >> (side == 0 ? G::MOVE_RIGHT_BIT : G::MOVE_LEFT_BIT)) & 1;
    }
    const auto line = right ? A.vln_right_rope : A.vln_left_rope;
    c->r[A6] = line;
    c->r[A9] = tested;
    c->r[A14] = side ? side - 1 : 0;
    // The selected wrestler supplies X and facing. The script owner's Z samples the rope.
    const auto rope_x = calc_line_x_for(c, line, anim.wrestler);
    const auto delta = x - rope_x;
    const auto distance = s32(delta) < 0 ? 0u - delta : delta;
    const auto limit = rd_word(c, args + 16);
    c->r[A1] = distance;
    c->r[A11] = ~0u;  // Both branches of the original in-ring check end with -1.
    if ((s32(distance) <= s32(limit)) == branch_if_close) anim.pc = rd_long(c, args + 32);
    return true;
}
bool ani_ifrope(gsp_t *c, AnimationCursor &anim) { return if_rope(c, anim, true); }
bool ani_ifnotrope(gsp_t *c, AnimationCursor &anim) { return if_rope(c, anim, false); }
// 82 (table per wrestler: x, y): the one held moved by his entry (x by his facing).
bool ani_oppoffset(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (!held || !grapple_partner(c, held)) return true;
    const auto fighter = static_cast<int16_t>(read_raw(c, held + P::WRESTLERNUM, 16));
    const auto table = rd_long(c, args);
    if (!table) return true;
    const auto row = table + 32 * fighter;
    const auto x = held + P::OBJ_XPOSINT;
    const auto previous_x = read_raw(c, x, 16);
    const auto dx = read_raw(c, row, 16);
    const auto facing = read_raw(c, held + P::FACING_DIR, 16);
    wr_word(c, x, facing & G::MOVE_RIGHT ? previous_x + dx : previous_x - dx);
    const auto y = held + P::OBJ_YPOSINT;
    const auto previous_y = read_raw(c, y, 16);
    wr_word(c, y, previous_y + read_raw(c, row + 16, 16));
    return true;
}
// 77: the back rope and the near side rope bounce.
bool ani_shakecorner(gsp_t *c, AnimationCursor &anim)
{
    set_animation_effect_context(c, anim);
    if (!send_rope_command(c, {G::ROPE_BACK, G::ROPE_BOUNCEUD, 1, std::nullopt}, anim.callback_slots))
        return false;
    const auto x = rd_word(c, anim.wrestler + P::OBJ_XPOSINT);
    c->r[A14] = x;
    return send_rope_command(c, {near_side_rope(x), G::ROPE_BOUNCEUD, 1, std::nullopt}, anim.callback_slots);
}
// 56 (damage): the wrestler hurts itself (negative: healed).
bool ani_damage(gsp_t *c, AnimationCursor &anim)
{
    const auto damage = 0u - anim.word(c);
    const auto player = fighter_word(c, anim.wrestler, FighterWord::roster_slot);
    set_animation_effect_context(c, anim);
    const AnimationEffectDepth depth(c, anim);
    return apply_strike_health(c, player, anim.slot, s32(damage));
}
// 52 (ticks): getting up takes so long (not when dizzy).
bool ani_getup(gsp_t *c, AnimationCursor &anim)
{
    const auto ticks = anim.unsigned_word(c);
    if (!read_raw(c, anim.wrestler + P::PLYR_DIZZY, 16))
        set_fighter_word(c, anim.wrestler, FighterWord::getup_time, ticks);
    return true;
}
// 76 (ticks; negative: and his meter at once): the one held (or hit) takes so long to get up (not when dizzy).
bool ani_opp_getup(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 16;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto victim = held_or_hit(c, anim.wrestler);
    if (!victim) return true;

    const auto ticks = static_cast<int16_t>(read_raw(c, args, 16));
    if (ticks < 0) wr_word(c, victim + P::DELAY_METER, 0);
    if (!read_raw(c, victim + P::PLYR_DIZZY, 16))
        set_fighter_word(c, victim, FighterWord::getup_time, static_cast<uint32_t>(ticks < 0 ? -ticks : ticks));
    return true;
}
// 20 (button bit): while that button is held, the frame holds, facing the opponent; on when it is let go.
bool ani_waitrelease(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 20);
    const auto buttons = rd_word(c, anim.wrestler + P::BUT_VAL_CUR);
    const auto bit = anim.word(c);
    c->r[A1] = bit;
    if (!((buttons >> (bit & 31)) & 1)) return true;

    const auto facing = fighter_word(c, anim.wrestler, FighterWord::next_facing);
    set_fighter_word(c, anim.wrestler, FighterWord::facing, facing);
    const bool right = (facing >> G::PLAYER_RIGHT_BIT) & 1;
    const auto control = rd_word(c, anim.wrestler + P::OBJ_CONTROL);
    const auto orientation = right ? control & ~D::M_FLIPH : control | D::M_FLIPH;
    wr_word(c, anim.wrestler + P::OBJ_CONTROL, orientation);
    c->r[A4] = anim.pc;
    c->r[A14] = orientation;
    set_result_flags(c, control);
    c->z = orientation == 0;
    return wait_one_tick(c, anim);
}
// 24 (x, y, z velocities): the one held (holding anyone) gets them, x by our facing.
bool ani_attachvel(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 3 * 32;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (!held || !grapple_partner(c, held)) return true;
    wr_long(c, held + P::OBJ_YVEL, rd_long(c, args + 32));
    wr_long(c, held + P::OBJ_ZVEL, rd_long(c, args + 64));
    const auto x = rd_long(c, args);
    const auto facing = read_raw(c, anim.wrestler + P::FACING_DIR, 16);
    wr_long(c, held + P::OBJ_XVEL, facing & G::MOVE_RIGHT ? x : 0u - x);
    return true;
}
// 23 (y speed): at least that.
bool ani_min_yvel(gsp_t *c, AnimationCursor &anim)
{
    const auto minimum = anim.addr(c);
    if (s32(rd_long(c, anim.wrestler + P::OBJ_YVEL)) < s32(minimum))
        wr_long(c, anim.wrestler + P::OBJ_YVEL, minimum);
    return true;
}

// 46 (range, x speed, script): after a hit, the one hit slides back from it - if he is within the range of the rope
// (in the ring) or of the apron's edge or the fence (outside) behind him; else the script goes there. The original's
// quirk stays: by the apron, the range is compared with his x itself.
bool ani_slide_back(gsp_t *c, AnimationCursor &anim)
{
    const auto range = anim.word(c);
    const auto speed = anim.addr(c);
    const auto alternate = anim.addr(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    auto &r = c->r;
    r[A8] = range;
    r[A9] = speed;
    r[A7] = alternate;
    const auto mode = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackWord::mode);
    if (!(mode & N::MODE_STATUS)) {
        anim.pc = alternate;
        return true;
    }

    const auto target = rd_long(c, anim.wrestler + P::WHOIHIT);
    const auto target_x = rd_word(c, target + P::OBJ_XPOSINT);
    const bool from_right = s32(rd_word(c, anim.wrestler + P::OBJ_XPOSINT)) > s32(target_x);
    r[A6] = target;
    r[A5] = target_x;
    const auto near = [&](uint32_t line) {
        const auto x = calc_line_x_for(c, line, target);
        const auto distance = x - target_x;
        return s32(s32(distance) < 0 ? 0u - distance : distance) <= s32(range);
    };
    bool slide;
    if (!fighter_word(c, anim.wrestler, FighterWord::ring_level)) {
        slide = near(from_right ? A.vln_left_rope : A.vln_right_rope);
    } else {
        const auto edge = calc_line_x_for(c, from_right ? A.vln_right_matedge : A.vln_left_matedge, anim.wrestler);
        const auto distance = from_right ? target_x - edge : edge - target_x;
        if (!edge || s32(distance) < 0) {
            slide = near(from_right ? A.vln_left_fence : A.vln_right_fence);
        } else {
            // The left-side apron path compares the range with the target's X, not the distance.
            slide = from_right ? s32(range) > s32(distance) : s32(range) <= s32(target_x);
        }
    }
    if (!slide) {
        anim.pc = alternate;
        return true;
    }
    hit(p_slide);
    const auto velocity = from_right ? 0u - speed : speed;
    r[A9] = velocity;
    wr_long(c, anim.wrestler + P::OBJ_XVEL, velocity);
    wr_word(c, anim.wrestler + P::OBJ_FRICTION, 0x3000);
    fighter_track(c, anim.wrestler, FighterTrack::main).write(TrackWord::mode, mode | N::MODE_FRICTION);
    return true;
}

// ANIM.ASM commands that select another script, hold its current frame or change wrestler state.
bool ani_slowmo(gsp_t *c, AnimationCursor &anim)
{
    wr_word(c, A.slowmo, anim.unsigned_word(c));
    return true;
}

bool ani_getup_wait(gsp_t *c, AnimationCursor &anim)
{
    const auto ticks = fighter_word(c, anim.wrestler, FighterWord::getup_time);
    if (!ticks) return true;
    prepare_legacy_command_state(c, anim, 53);
    set_result_flags(c, ticks);
    return wait_one_tick(c, anim);
}

bool ani_rot(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 126);
    c->r[A14] = 1;
    anim.track(c).write(TrackWord::ticks, 1);
    return false;
}

bool ani_rndper(gsp_t *c, AnimationCursor &anim)
{
    const auto chance = anim.word(c);
    const auto target = anim.addr(c);
    c->r[A2] = target;
    const AnimationEffectDepth depth(c, anim);
    if (roll_chance(c, chance)) anim.pc = target;
    return true;
}

bool ani_setoppfacing(gsp_t *c, AnimationCursor &anim)
{
    const auto held = grapple_partner(c, anim.wrestler);
    if (held && grapple_partner(c, held))
        set_fighter_word(c, held, FighterWord::facing, read_raw(c, held + P::NEW_FACING_DIR, 16));
    return true;
}

uint32_t animation_opponent(gsp_t *c, uint32_t wrestler)
{
    const auto number = fighter_target(c, wrestler, TargetField::slot);
    return wrestler_at_slot(c, A.process_ptrs + 32 * number);
}

bool ani_ifopp(gsp_t *c, AnimationCursor &anim)
{
    const auto other = animation_opponent(c, anim.wrestler);
    const auto wrestler_number = fighter_word(c, other, FighterWord::character);
    const auto address = anim.wrestler + P::ANIMODE;
    const auto mode = read_raw(c, address, 16) & ~N::MODE_STATUS;
    c->r[A11] = wrestler_number;
    wr_word(c, address, mode);
    for (auto value = anim.word(c); s32(value) >= 0; value = anim.word(c)) {
        if (value != wrestler_number) continue;
        wr_word(c, address, mode | N::MODE_STATUS);
        while (s32(anim.word(c)) >= 0) {}
        break;
    }
    return true;
}

bool ani_ringcheck(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 32;
    const auto other = animation_opponent(c, anim.wrestler);
    c->r[A11] = other;
    if (fighter_word(c, anim.wrestler, FighterWord::ring_level) != fighter_word(c, other, FighterWord::ring_level))
        anim.pc = rd_long(c, args);
    return true;
}

bool ani_hmbwait(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 103);
    const auto args = anim.pc;
    anim.pc = gsp_add(c, args, 48, 0);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto blocker = fighter_word(c, anim.wrestler, FighterWord::hit_blocker);
    c->r[A1] = blocker;
    c->r[A14] = anim.pc;
    set_result_flags(c, blocker);
    if (blocker) {
        anim.track(c).write(TrackWord::ticks, rd_word(c, args + 32));
        return false;
    }

    const auto mode = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackWord::mode);
    const bool missed = !(mode & N::MODE_STATUS);
    c->r[A14] = mode;
    set_result_flags(c, mode);
    c->z = missed;
    // MOVE from script memory to ANICNT preserves Z from the hit/block test.
    anim.track(c).write(TrackWord::ticks, rd_word(c, args + (missed ? 16 : 0)));
    return missed;
}

bool ani_changeanim_tbl(gsp_t *c, AnimationCursor &anim)
{
    const auto fighter = static_cast<int16_t>(read_raw(c, anim.wrestler + P::WRESTLERNUM, 16));
    const auto table = anim.addr(c);
    anim.pc = animation_table_script(c, table, fighter);
    anim.track(c).write(TrackLong::script, anim.pc);
    return true;
}

bool compare_repeat_count(gsp_t *c, AnimationCursor &anim, bool less)
{
    const auto count = static_cast<int16_t>(read_raw(c, anim.wrestler + P::RPT_COUNT, 16));
    const auto threshold = static_cast<int16_t>(anim.unsigned_word(c));
    anim.pc = (count < threshold) == less ? rd_long(c, anim.pc) : anim.pc + 32;
    return true;
}
bool ani_if_rptcount_ge(gsp_t *c, AnimationCursor &anim)
{
    return compare_repeat_count(c, anim, false);
}
bool ani_if_rptcount_lt(gsp_t *c, AnimationCursor &anim)
{
    return compare_repeat_count(c, anim, true);
}

bool ani_opp_face(gsp_t *c, AnimationCursor &anim)
{
    const auto facing = anim.unsigned_word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, held) == anim.wrestler)
        set_fighter_word(c, held, FighterWord::facing, facing_for_image(c, held, facing));
    return true;
}

bool ani_setflag(gsp_t *c, AnimationCursor &anim)
{
    const auto status = anim.wrestler + P::STATUS_FLAGS;
    const auto previous = rd_long(c, status);
    wr_long(c, status, previous | anim.addr(c));
    return true;
}

bool ani_shakeropes(gsp_t *c, AnimationCursor &anim)
{
    const auto strength = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    c->r[A1] = G::ROPE_BOUNCEUD;
    c->r[A2] = strength;
    const auto outside = fighter_word(c, anim.wrestler, FighterWord::ring_level);
    c->r[A14] = outside;
    if (outside) return true;

    set_animation_effect_context(c, anim);
    if (!send_rope_command(c, {G::ROPE_BACK, G::ROPE_BOUNCEUD, strength & 3, std::nullopt}, anim.callback_slots))
        return false;
    const auto control = rd_word(c, anim.wrestler + P::OBJ_CONTROL);
    c->r[A14] = control;
    const auto side = control & D::M_FLIPH ? G::ROPE_LEFT : G::ROPE_RIGHT;
    if (!send_rope_command(c, {side, G::ROPE_BOUNCEUD, strength & 3, std::nullopt}, anim.callback_slots))
        return false;
    return call_animation_effect<play_sound_effect>(c, anim, {{A0, 0x3c}});
}

bool ani_set_target(gsp_t *c, AnimationCursor &anim)
{
    const auto area = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    set_animation_effect_context(c, anim);
    // This command receives the already selected target in A11.
    c->r[A0] = area;
    set_target_offsets(c);
    return true;
}

bool ani_superslave(gsp_t *c, AnimationCursor &anim)
{
    const auto table = anim.addr(c);
    const auto index = anim.word(c);
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    auto &r = c->r;
    r[A5] = table;
    r[A6] = index;
    r[A11] = held;
    if (grapple_partner(c, held) != anim.wrestler) return true;

    const auto fighter = fighter_word(c, held, FighterWord::character);
    const auto row = rd_long(c, table + 32 * fighter) + low_product(c, 80, index);
    const auto frame = rd_long(c, rd_long(c, row));
    fighter_track(c, held, FighterTrack::main).write(TrackLong::frame, frame);
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::x, read_raw(c, row + 32, 16));
    set_fighter_grapple_offset(c, anim.wrestler, GrappleOffset::y, read_raw(c, row + 48, 16));
    const auto facing = fighter_word(c, anim.wrestler, FighterWord::facing);
    const auto control = linked_image_control(c, held, facing, read_raw(c, row + 64, 16) != 0);
    wr_word(c, held + P::OBJ_CONTROL, control);
    r[A3] = control;
    r[A5] = row + 80;
    return true;
}

bool ani_rawsound(gsp_t *c, AnimationCursor &anim)
{
    const auto sound = anim.word(c);
    set_animation_effect_context(c, anim);
    set_result_flags(c, sound);
    const AnimationEffectDepth depth(c, anim);
    return call_sound_word(c, sound);
}

bool ani_singlestep(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 78);
    const Frame frame(c);
    const auto pressed = read_pressed_buttons(c);
    if (pressed) return true;
    anim.track(c).write(TrackWord::ticks, 0);
    return false;
}

bool ani_snot(gsp_t *c, AnimationCursor &anim)
{
    const auto wake = anim.addr(c);
    const auto args = anim.pc;
    anim.pc += 4 * 16;
    return spawn_animation_child(c, anim, anim.wrestler, args, 0, wake);
}

bool ani_waithitgnd2(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 111);
    const auto speed = rd_long(c, anim.wrestler + P::OBJ_YVEL);
    set_result_flags(c, speed);
    if (s32(speed) > 0) return wait_one_tick(c, anim);

    // On the self-landing path the original's write base is Y, not the wrestler address.
    auto write_base = landing_partner(c, anim, c->r[A14]);
    uint32_t ground = 0;
    bool partner_landed = false;
    if (write_base) {
        const auto y = rd_word(c, write_base + P::OBJ_YPOSINT);
        const auto offset = rd_word(c, anim.pc);
        ground = fighter_word(c, write_base, FighterWord::ground_height) + offset;
        c->r[A1] = y;
        c->r[A14] = offset;
        gsp_sub(c, y, ground, 0);
        partner_landed = s32(y) <= s32(ground);
    }
    if (!partner_landed) {
        const auto y = rd_word(c, anim.wrestler + P::OBJ_YPOSINT);
        const auto offset = rd_word(c, anim.pc);
        ground = fighter_word(c, anim.wrestler, FighterWord::ground_height) + offset;
        c->r[A14] = offset;
        c->r[A2] = ground;
        gsp_sub(c, y, ground, 0);
        if (s32(y) > s32(ground)) return wait_one_tick(c, anim);
        write_base = y;
    }
    c->r[A0] = write_base;
    const auto height = gsp_sll(c, ground, 16);
    c->r[A2] = height;
    wr_long(c, write_base + P::OBJ_YPOS, height);
    if (!play_animation_bounce_sound(c, anim)) return false;
    anim.pc = gsp_add(c, anim.pc, 16, 0);
    c->r[A14] = anim.pc;
    return true;
}

bool ani_set_opp_xvel(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 48;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto held = grapple_partner(c, anim.wrestler);
    if (grapple_partner(c, held) != anim.wrestler) return true;
    auto speed = rd_long(c, args);
    const auto relative = read_raw(c, args + 32, 16);
    if (relative) {
        const auto direction = relative == 1 ? P::FACING_DIR : relative == 2 ? P::PLYR_HIT_SIDE : P::NEW_FACING_DIR;
        if (!(read_raw(c, anim.wrestler + direction, 16) & G::MOVE_RIGHT)) speed = 0u - speed;
    }
    wr_long(c, held + P::OBJ_XVEL, speed);
    return true;
}

bool ani_waithitany(gsp_t *c, AnimationCursor &anim)
{
    prepare_legacy_command_state(c, anim, 121);
    const auto y = rd_word(c, anim.wrestler + P::OBJ_YPOSINT);
    const auto ground = fighter_word(c, anim.wrestler, FighterWord::ground_height);
    c->r[A0] = y;
    c->r[A1] = ground;
    gsp_sub(c, y, ground, 0);
    if (s32(y) <= s32(ground)) return play_animation_bounce_sound(c, anim);

    const auto mode = fighter_track(c, anim.wrestler, FighterTrack::main).read(TrackWord::mode);
    const bool stalled = !(mode & N::MODE_STATUS);
    c->r[A14] = mode;
    set_result_flags(c, mode);
    c->z = stalled;
    return stalled ? wait_one_tick(c, anim) : true;
}

bool ani_leapatopp(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    anim.pc += 10 * 16;
    anim.track(c).write(TrackLong::cursor, anim.pc);
    const auto closest = static_cast<int16_t>(fighter_target_slot_bits(c, anim.wrestler));
    const auto opponent = wrestler_process_at(c, static_cast<uint32_t>(closest));
    anim.leap_height.value = leap_at_opponent(c, anim.wrestler, opponent, args);
    anim.leap_height.valid = true;
    return true;
}

bool ani_leapatpos(gsp_t *c, AnimationCursor &anim)
{
    leap_at_position(c, anim.wrestler, anim.pc);
    anim.pc += 5 * 16;
    return true;
}

bool ani_slideatopp(gsp_t *c, AnimationCursor &anim)
{
    const auto args = anim.pc;
    // Eight words: ticks, long velocity, Z limit, target area and three box offsets.
    anim.pc += 8 * 16;
    const auto ticks = static_cast<int16_t>(read_raw(c, args, 16));
    const auto area = static_cast<int16_t>(read_raw(c, args + 4 * 16, 16));
    const auto closest = fighter_target_slot_bits(c, anim.wrestler);
    const auto opponent = wrestler_process_at(c, closest);
    slide_at_opponent(c, anim.wrestler, opponent, static_cast<uint32_t>(ticks), rd_long(c, args + 16), area);
    return true;
}

struct CommandEntry {
    using CursorCommand = bool (*)(gsp_t *, AnimationCursor &);
    CursorCommand direct = nullptr;
    Probe *probe = nullptr;

    CommandEntry() = default;
    CommandEntry(CursorCommand handler, Probe *p, std::true_type) : direct(handler), probe(p) {}
};
#define CMD_NAMED(n, name, symbol, fn) {n, CommandEntry{fn, new Probe("anim (C++): command " #name), \
    std::bool_constant<animation_abi::fighter_commands[n].label == "_" #symbol>{}}}
#define CMD_AS(n, name, fn) CMD_NAMED(n, name, name, fn)
#define CMD(n, f) CMD_AS(n, f, f)
const std::pair<int, CommandEntry> kCommands[] = {
    // THROW1 and the three MAX handlers in the shipped source only save the script PC.
    CMD_AS(25, ani_throw1, ani_zip), CMD_NAMED(43, ani_zip_43, ani_zip, ani_zip),
    CMD_AS(60, ani_max_x, ani_zip), CMD_AS(61, ani_max_z, ani_zip), CMD_AS(62, ani_max_y_vel, ani_zip),
    CMD(8, ani_leapatopp), CMD(39, ani_leapatpos),
    CMD(96, ani_slideatopp),
    CMD(36, ani_shakeropes), CMD(59, ani_set_target), CMD(63, ani_superslave), CMD(65, ani_rawsound),
    CMD(78, ani_singlestep), CMD(87, ani_snot), CMD(111, ani_waithitgnd2), CMD(112, ani_set_opp_xvel),
    CMD(121, ani_waithitany),
    CMD(19, ani_slowmo), CMD(53, ani_getup_wait), CMD(67, ani_rndper), CMD(85, ani_setoppfacing),
    CMD(86, ani_ifopp), CMD(92, ani_ringcheck), CMD(103, ani_hmbwait), CMD(118, ani_changeanim_tbl),
    CMD(119, ani_if_rptcount_ge), CMD(120, ani_if_rptcount_lt), CMD(126, ani_rot),
    CMD(129, ani_opp_face), CMD(130, ani_setflag),
    CMD(0, ani_zip),          CMD(1, ani_repeat),    CMD(2, ani_setmode),   CMD(3, ani_zerovels),
    CMD(4, ani_setplyrmode),  CMD(5, ani_set_yvel),  CMD(6, ani_attack_on), CMD(7, ani_attack_off),
    CMD(12, ani_xflip),       CMD(15, ani_gravity_on), CMD(16, ani_gravity_off), CMD(17, ani_goto),
    CMD(22, ani_friction),    CMD(29, ani_ifstatus), CMD(30, ani_code),     CMD(32, ani_changeanim),
    CMD(38, ani_setspeed),    CMD(40, ani_zero_xzvels), CMD(44, ani_set_xvel), CMD(45, ani_ifnotstatus),
    CMD(48, ani_set_zvel),    CMD(73, ani_end),
    CMD(10, ani_detach),      CMD(11, ani_waithitgnd), CMD(21, ani_offset),  CMD(27, ani_setfacing),
    CMD(33, ani_faceup),      CMD(34, ani_facedown), CMD(71, ani_ifbuttons), CMD(83, ani_ifblocked),
    CMD(89, ani_if_butcount_lt), CMD(95, ani_set_wrestler_xflip), CMD(97, ani_clr_butcount), CMD(107, ani_setlong),
    CMD(26, ani_sound),       CMD(31, ani_shaker),   CMD(116, ani_add_move), CMD(117, ani_startattack),
    CMD(79, ani_superslave2),
    CMD(18, ani_attachz),     CMD_AS(47, ani_clr_damage, ani_zip), CMD(54, ani_clr_stars), CMD(58, ani_clr_status),
    CMD(64, ani_slaveanim),   CMD(68, ani_waithitopp), CMD(101, ani_createproc), CMD(104, ani_safe_time),
    CMD(110, ani_setoppvels), CMD(114, ani_inc_combo_count), CMD(125, ani_ground), CMD(128, ani_clear_climb),
    CMD(49, ani_checkword),   CMD(50, ani_face),     CMD(51, ani_setword),   CMD(57, ani_start_dizzy),
    CMD(70, ani_ifoppmode),   CMD(72, ani_ifnohitblock), CMD(80, ani_setoppmode), CMD(81, ani_clroppmode),
    CMD(88, ani_if_butcount_ge), CMD(106, ani_xflip_opp), CMD(108, ani_immobilize),
    CMD(13, ani_bounce),      CMD(14, ani_attack_on_z), CMD(41, ani_rope_z), CMD(90, ani_if_rptcount),
    CMD(91, ani_ifnot_rptcount), CMD(98, ani_set_rptcount), CMD(99, ani_dec_rptcount), CMD(113, ani_set_attach),
    CMD(115, ani_clear_combo_count),
    CMD(9, ani_attach),       CMD(28, ani_pause),    CMD(35, ani_bouncerope), CMD(37, ani_bendrope),
    CMD(42, ani_loop),        CMD(55, ani_shakeall), CMD(102, ani_target),   CMD(105, ani_setopp_plyrmode),
    CMD(109, ani_xflip_tbl),  CMD(122, ani_draw_name), CMD(123, ani_set_idiot), CMD(127, ani_scroll_ctrl),
    CMD(84, ani_waitroll),    CMD(93, ani_debrisat), CMD(94, ani_debris),   CMD(100, ani_shadowtrail),
    CMD(66, ani_damageopp),   CMD(69, ani_attchimage), CMD(124, ani_attchimage2),
    CMD(20, ani_waitrelease), CMD(23, ani_min_yvel), CMD(24, ani_attachvel), CMD(52, ani_getup),
    CMD(56, ani_damage),      CMD(74, ani_ifrope),   CMD(75, ani_ifnotrope), CMD(76, ani_opp_getup),
    CMD(77, ani_shakecorner), CMD(82, ani_oppoffset), CMD(46, ani_slide_back),
};
#undef CMD
#undef CMD_AS
#undef CMD_NAMED
static_assert(std::size(kCommands) == std::size(animation_abi::fighter_commands));
CommandEntry command_table[std::size(animation_abi::fighter_commands)];
bool fill_commands(std::string &error)
{
    std::array<bool, std::size(kCommands)> seen{};
    for (const auto &[n, e] : kCommands) {
        if (seen[n]) {
            error = "duplicate fighter animation command";
            return false;
        }
        seen[n] = true;
        command_table[n] = e;
    }
    return true;
}

// The cursor drives the stream. Remaining register-based effects receive their original
// call depth only while they run (random draws and process creation can observe SP). `carry` reports
// the answer the original leaves: the frame's computed bit, or the command handler's flag when it
// finishes before a frame.
Ran read_script(gsp_t *c, AnimationCursor anim, LeapHeight *leap_height = nullptr, bool *carry = nullptr)
{
    auto &r = c->r;
    for (;;) {
        const auto command_pc = anim.pc;
        const auto word = anim.word(c);
        if (s32(word) <= 0) {
            const auto n = word & 0xff;
            // SET_YVEL leaves A3 alone. ANI_CODE publishes the height unless its target also preserves it.
            if (n != (N::ANI_SET_YVEL & 0xffu) && n != (N::ANI_CODE & 0xffu))
                publish_leap_height(c, anim.leap_height);
            if (n < std::size(command_table)) {
                const auto &entry = command_table[n];
                hit(*entry.probe);
                if (!entry.direct(c, anim)) {
                    publish_leap_height(c, anim.leap_height);
                    if (carry) *carry = c->c != 0;  // the handler finished before its frame
                    return Ran::Done;
                }
                anim.track(c).write(TrackLong::cursor, anim.pc);
                continue;
            }
            if (!defer_unknown_animation_opcode(c, n, command_pc)) {
                if (carry) *carry = c->c != 0;
                return Ran::Done;
            }
            set_result_flags(c, r[A0]);
            set_animation_effect_context(c, anim);
            hit(r[A0] == 0 ? p_zip : p_command);
            return Ran::Handler;
        }

        hit(p_frame);
        const auto speed = fighter_animation_speed(c, anim.wrestler);
        const auto ticks = (gsp_zext(word, c->fs[1]) * speed) >> 8;
        const auto hyper = rd_word(c, A.hyper_speed_on);
        const auto shift = (0u - hyper) & 31;
        const auto duration = ticks >> shift;
        const auto track = anim.track(c);
        track.write(TrackWord::ticks, duration);
        const auto image = load_field(c, anim.addr(c), 1);
        track.write(TrackLong::frame, image);
        track.write(TrackLong::cursor, anim.pc);

        r[A0] = image;
        r[A1] = duration;
        r[A4] = anim.pc;
        r[A14] = hyper;
        const bool computed = shift ? ((ticks >> (shift - 1)) & 1) != 0 : false;
        c->c = computed;
        set_result_flags(c, image);
        if (carry) *carry = computed;
        if (leap_height) *leap_height = anim.leap_height;
        else publish_leap_height(c, anim.leap_height);
        return Ran::Done;
    }
}

// One tick of the animation at A10: false = its frame goes on (or it ended); true = the script is to be read.
bool due(gsp_t *c)
{
    uint32_t *r = c->r;
    const auto track = animation_track_at(c, r[A13], r[A10]);
    if (((r[A0] = track.read(TrackWord::mode)) >> N::MODE_END_BIT) & 1) {
        hit(p_ended);
        return false;
    }
    r[A0] = track.read(TrackWord::ticks) - 1;
    track.write(TrackWord::ticks, r[A0]);
    return s32(r[A0]) <= 0;
}

// `CALLR animate` from C++: the handler of a command is called (its return is animate's); the rest of the script runs
// in the machine from _next_command.
bool animate(gsp_t *c)
{
    if (!due(c)) return true;
    c->r[A4] = animation_track_at(c, c->r[A13], c->r[A10]).read(TrackLong::cursor);
    Ran ran;
    {
        const Frame f(c);  // the script runs in animate's frame (what its commands call is that deep)
        ran = read_script(c, {c->r[A13], c->r[A10], c->r[A4]});
    }
    if (ran == Ran::Done) return !c->stop;
    return call_legacy_animation_opcode(c, 1);
}

// animate_wrestler1 / 2: one of a13's animations.
bool animate_one(gsp_t *c, uint32_t mode_field)
{
    hit(p_tick);
    const Keep4_10 keep(c);
    c->r[A10] = c->r[A13] + mode_field;
    return animate(c);
}

// In the machine: the interpreter where a handler jumped back to it (or where `animate` was CALLed). Returns from
// animate at a frame; jumps to the next command's handler.
int run_in_machine(gsp_t *c, bool reload, bool tick)
{
    if (tick && !due(c)) return returns(c);
    if (reload) c->r[A4] = animation_track_at(c, c->r[A13], c->r[A10]).read(TrackLong::cursor);
    if (read_script(c, {c->r[A13], c->r[A10], c->r[A4]}) == Ran::Done) return c->stop ? 1 : returns(c);
    return jump_legacy_animation_opcode(c);
}

int at_animate(gsp_t *c) { return run_in_machine(c, true, true); }
int at_next_command(gsp_t *c) { return run_in_machine(c, true, false); }
int at_next_command1(gsp_t *c) { return run_in_machine(c, false, false); }

bool begin_animation(gsp_t *c, uint32_t wrestler, uint32_t field, uint32_t script,
                     AnimationStart start, unsigned caller_slots, LeapHeight *leap_height = nullptr,
                     bool *carry = nullptr)
{
    if (leap_height) leap_height->valid = false;
    auto &r = c->r;
    const auto slot = wrestler + field;
    const auto track = animation_track_at(c, wrestler, slot);
    if (start == AnimationStart::if_changed) {
        r[A2] = track.read(TrackWord::mode);
        if (!(r[A2] & N::MODE_END) && (r[A2] = track.read(TrackLong::script)) == script) {
            hit(p_same);
            // A caller can branch on the equality comparison even when the script is kept.
            set_result_flags(c, 0);
            c->c = 0;
            r[A0] = script;
            if (carry) *carry = false;
            return true;
        }
    }
    hit(p_switch);
    track.write(TrackLong::script, script);
    track.write(TrackLong::cursor, script);
    track.write(TrackWord::mode, 0);
    if (field == P::ANIMODE) wr_long(c, wrestler + P::OBJ_GRAVITY, G::GRAVITY);
    // Starting the first tick consumes the initial count of one immediately.
    hit(p_tick);
    track.write(TrackWord::ticks, 0);
    const auto a4 = r[A4], a10 = r[A10];
    // animate_wrestler, its two saved registers and animate's own call.
    const unsigned slots = caller_slots + 4;
    bool ran_carry = false;
    const auto ran = read_script(c, {wrestler, slot, script, slots}, leap_height, &ran_carry);
    bool ok;
    if (ran == Ran::Done) {
        ok = !c->stop;
        if (carry) *carry = ran_carry;
    } else {
        // The command handler can finish before a frame; its own flag is the answer.
        ok = call_legacy_animation_opcode(c, slots);
        if (carry) *carry = c->c != 0;
    }
    r[A4] = a4;
    r[A10] = a10;
    set_result_flags(c, a4);
    return ok;
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

// Older animation callbacks and the sound path can still read this result in A3.
void publish_leap_height(gsp_t *c, LeapHeight &height)
{
    if (!height.valid) return;
    c->r[A3] = height.value;
    height.valid = false;
}

bool start_fighter_animation(gsp_t *c, uint32_t wrestler, uint32_t script, AnimationStart start,
                             LeapHeight *leap_height, unsigned caller_slots, bool *carry)
{
    const auto owner = c->r[A13];
    const bool ok = begin_animation(c, wrestler, P::ANIMODE, script, start, caller_slots, leap_height, carry);
    c->r[A13] = owner;
    return ok;
}

bool animate_walk_track(gsp_t *c, uint32_t fighter, uint32_t script, WalkTrack track,
                        WalkDirections &directions, unsigned caller_slots)
{
    // Legacy animation commands can observe these inputs during the immediate tick.
    c->r[A3] = directions.movement;
    c->r[A4] = directions.facing;
    const auto owner = c->r[A13];
    const auto field = track == WalkTrack::torso ? P::ANIMODE2 : P::ANIMODE;
    const bool ok = begin_animation(c, fighter, field, script, AnimationStart::if_changed, caller_slots);
    c->r[A13] = owner;
    directions = {c->r[A3], c->r[A4]};
    return ok;
}

bool finish_flung_run(gsp_t *c) { return finish_run(c); }

bool finish_flung_run_for(gsp_t *c, uint32_t fighter)
{
    constexpr auto vertical = G::MOVE_UP | G::MOVE_DOWN;
    const auto facing = fighter_word(c, fighter, FighterWord::facing);
    wr_word(c, fighter + P::USR_VAR1, 0);
    wr_word(c, fighter + P::RUN_TIME, 0);
    set_fighter_word(c, fighter, FighterWord::move_direction, facing);
    set_fighter_word(c, fighter, FighterWord::facing, facing | (fighter_word(c, fighter, FighterWord::next_facing) & vertical));
    const auto script = rd_long(c, A.run_anims + 32 * fighter_word(c, fighter, FighterWord::character));
    if (!start_fighter_animation(c, fighter, script, AnimationStart::restart, nullptr, 2)) return false;
    if (fighter_word(c, fighter, FighterWord::mode) != P::MODE_DEAD) set_fighter_word(c, fighter, FighterWord::mode, P::MODE_RUNNING);
    wr_word(c, fighter + P::DELAY_BUTNS, 1);
    return true;
}

void prepare_running_direction(gsp_t *c, uint32_t fighter)
{
    constexpr auto horizontal = G::MOVE_LEFT | G::MOVE_RIGHT;
    constexpr auto vertical = G::MOVE_UP | G::MOVE_DOWN;
    const auto facing = fighter_word(c, fighter, FighterWord::facing);
    auto direction = rd_word(c, fighter + P::STICK_VAL_CUR) & horizontal;
    if (!direction) {
        hit(run_facing);
        direction = facing & horizontal;
    }
    if (direction != (facing & horizontal)) {
        hit(run_turn);
        const auto new_facing = direction | (facing & vertical);
        set_fighter_word(c, fighter, FighterWord::next_facing, new_facing);
        set_fighter_word(c, fighter, FighterWord::facing, new_facing);
    }
    set_fighter_word(c, fighter, FighterWord::getup_time, 0);
}

bool start_fighter_run(gsp_t *c, uint32_t fighter)
{
    disable_fighter_hint(c, fighter, 1);
    prepare_running_direction(c, fighter);
    return finish_flung_run_for(c, fighter);
}

bool animate_wrestler(gsp_t *c)
{
    const Keep4_10 keep(c);
    if ((c->r[A0] = rd_long(c, A.match_time)) == 0) return true;
    for (uint32_t field : {P::ANIMODE, P::ANIMODE2}) {
        hit(p_tick);
        c->r[A10] = c->r[A13] + field;
        if (!animate(c)) return false;
    }
    return true;
}
bool animate_wrestler1(gsp_t *c) { return animate_one(c, P::ANIMODE); }
bool animate_wrestler2(gsp_t *c) { return animate_one(c, P::ANIMODE2); }
bool change_anim1(gsp_t *c) { return begin_animation(c, c->r[A13], P::ANIMODE, c->r[A0], AnimationStart::if_changed, 0); }
bool change_anim1a(gsp_t *c) { return begin_animation(c, c->r[A13], P::ANIMODE, c->r[A0], AnimationStart::restart, 0); }
bool change_anim1a_answer(gsp_t *c, bool &answer) { return begin_animation(c, c->r[A13], P::ANIMODE, c->r[A0], AnimationStart::restart, 0, nullptr, &answer); }
bool restart_animation_from_input_task(gsp_t *c, uint32_t fighter, uint32_t script)
{
    if (c->running_slice == GSP_DIRECT_TASK)
        return start_fighter_animation(c, fighter, script, AnimationStart::restart);

    // The original SWAP makes the fighter the current process for change_anim1a.
    c->r[A8] = c->r[A13];
    c->r[A13] = fighter;
    set_result_flags(c, c->r[A0] = script);
    if (!call_cpp<change_anim1a>(c)) return false;
    std::swap(c->r[A13], c->r[A8]);
    return true;
}
bool change_anim2(gsp_t *c) { return begin_animation(c, c->r[A13], P::ANIMODE2, c->r[A0], AnimationStart::if_changed, 0); }
bool change_anim2a(gsp_t *c) { return begin_animation(c, c->r[A13], P::ANIMODE2, c->r[A0], AnimationStart::restart, 0); }

bool register_anim(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_animation_legacy(s);
    bind_roll(s);
    bind_animation_geometry(s);
    bind_match_roster(s);
    bind_rope_commands(s);
    bind_block_sounds(s);
    bind_crowd_tracks(s);
    bind_wrestler_screams(s);
    bind_move_comments(s);
    bind_award_icons(s);
    bind_voice_queue(s);
    bind_player_hints(s);
    bind_health_adjustment(s);
    bind_meter_display(s);
    bind_ladder_match(s);
    bind_mat_sounds(s);
    bind_screen_shake(s);
    bind_combo_counter(s);
    bind_combo_message(s);
    bind_input_direction(s);
    bind_animation_particles(s);
    bind_sweat(s);
    A = {s("match_time"), s("hyper_speed_on"),
         s("animate_wrestler"), s("animate_wrestler1"), s("animate_wrestler2"), s("animate"), s("_next_command"),
         s("_next_command1"), s("change_anim1"), s("change_anim1a"), s("change_anim2"), s("change_anim2a"),
         s("round_tickcount"),
         s("PCNT"), s("__blk480#ok"), s("__blk480#ok2")};
    bind_animation_motion(s);
    A.lockup = bind_lockup(s);
    bind_animation_checks(s);
    bind_sequence_callbacks(s);
    bind_ladder_pose_effects(s);
    bind_coffin_animation(s);
    bind_animation_sounds(s);
    bind_held_controls(s);
    bind_process_lists(s);
    bind_process_ptrs(s);
    A.slowmo = s("slowmo");
    bind_climb_exits(s);
    A.flung_run = s("__blk373#dorun_flung");
    A.run_anims = s("__blk373#run_anims");
    A.fall_impact_table = s("fall_back_tbl");
    A.ground_impact_table = s("hitonground_tbl");
    A.num_opps = s("NUM_OPPS");
    spin_slam = {s("__blk1002#keep_ongrnd"), s("YOKSEQ3::__blk1002.keep_ongrnd.wake"), s("PRCSLP"), s("SUCIDE")};
    const struct {
        const char *symbol;
        bool (*invoke)(gsp_t *);
        gsp_native_fn entry;
        std::optional<bool> (*spawn)(gsp_t *, const AnimationParticleCall &) = nullptr;
    } scripts[] = {
        {"__blk1002#set_immob", invoke_callback<defer_spin_slam_immobilization>, entry<defer_spin_slam_immobilization>},
        {"__blk503#dead_or_dying", invoke_callback<react_dead_or_dying>},
        {"DO_EYES", invoke_callback<scatter_eyes>, nullptr, try_animation_eyes},
        {"BROKEN_ARM_BLOOD", invoke_callback<broken_arm_blood>, nullptr, try_animation_blood},
        {"create_impact", invoke_callback<request_impact<ImpactKind::regular>>, nullptr, try_animation_impact<ImpactKind::regular>},
        {"create_impact2", invoke_callback<request_impact<ImpactKind::fire_kick>>, nullptr, try_animation_impact<ImpactKind::fire_kick>},
        {"create_impact3", invoke_callback<request_impact<ImpactKind::fire_punch>>, nullptr, try_animation_impact<ImpactKind::fire_punch>},
        {"create_impact4", invoke_callback<request_impact<ImpactKind::uppercut>>, nullptr, try_animation_impact<ImpactKind::uppercut>},
        {"create_impact5", invoke_callback<request_impact<ImpactKind::pin>>, nullptr, try_animation_impact<ImpactKind::pin>},
        {"create_impact_salt", invoke_callback<request_impact<ImpactKind::salt>>, nullptr, try_animation_impact<ImpactKind::salt>},
        {"create_impact_flykick", invoke_callback<request_impact<ImpactKind::flying_kick>>, nullptr, try_animation_impact<ImpactKind::flying_kick>},
        {"create_bucket_salt", invoke_callback<request_salt_bucket>, nullptr, try_animation_salt_bucket},
        {"tgt_ground", invoke_leaf<tgt_ground>},
        {"set_target_offsets", invoke_leaf<set_target_offsets>},
        {"__blk373#ok2", invoke_callback<prepare_flung_run>, entry<prepare_flung_run>},
        {"__blk373#x_flip", invoke_callback<flip_flung_facing>, entry<flip_flung_facing>},
        {"set_tbukl_airmode", invoke_callback<set_air_mode>, entry<set_air_mode>},
        {"target_whoihit", invoke_callback<target_hit_wrestler>, entry<target_hit_wrestler>},
        {"setup_freetoss", invoke_callback<prepare_free_toss>, entry<prepare_free_toss>},
        {"get_leap", invoke_callback<choose_leap>},
        {"shake_all_ropes", shake_all_ropes},
        {"DO_COMBO_MESS", invoke_callback<combo_message>},
        {"hit_nearest", invoke_callback<pin_nearest>, entry<pin_nearest>},
        {"set_raisearm_bit", invoke_callback<mark_raised_arm>, entry<mark_raised_arm>},
        {"drone_change_back", invoke_callback<restore_human_control_cpp>, entry<restore_human_control_cpp>},
        {"set_tbukl_confine", confine_turnbuckle_callback},
        {"__blk373#setup_run", invoke_run_start},
        {"free_toss_check", invoke_callback<check_free_toss>, entry<check_free_toss>},
        {"fix_bnc_flip", invoke_callback<face_ring_center>, entry<face_ring_center>},
        {"spunch_delay", invoke_callback<check_fling_delay>, entry<check_fling_delay>},
        {"HRTSEQ4::choose_2or4", invoke_callback<select_throw_direction>, entry<select_throw_direction>},
        {"RZRSEQ4::choose_2or4", invoke_callback<select_throw_direction>, entry<select_throw_direction>},
        {"SHNSEQ4::choose_2or4", invoke_callback<select_throw_direction>, entry<select_throw_direction>},
        {"__blk517#choose_2or4", invoke_callback<select_throw_direction>, entry<select_throw_direction>}
    };
    static_assert(std::size(scripts) == std::tuple_size_v<decltype(callbacks)>);
    for (unsigned i = 0; i < callbacks.size(); ++i) {
        const auto address = s(scripts[i].symbol);
        if (!error.empty()) return false;
        callbacks[i] = {address, scripts[i].invoke, scripts[i].spawn};
        if (scripts[i].entry && !register_native_entry(address, scripts[i].entry, scripts[i].symbol)) {
            error = std::string("cannot register animation callback ") + scripts[i].symbol;
            return false;
        }
    }
    A.process_ptrs = s("process_ptrs");
    A.right_rproc = s("right_rproc");
    A.left_rproc = s("left_rproc");
    bind_random(s);
    for (const auto &[field, name] : {std::pair{&A.reduce_bog, "reduce_bog"},
                                      {&A.move_name_annc, "MOVE_NAME_ANNC"}, {&A.allow_offscrn, "allow_offscrn"},
                                      {&A.p1rounds, "p1rounds"}, {&A.p2rounds, "p2rounds"},
                                      {&A.arw_bwait, "arw_bwait"}, {&A.no_debris, "no_debris"},
                                      {&A.react_debris, "react_debris"},
                                      {&A.shadow_gen, "shadow_gen"},
                                      {&A.royal_rumble, "royal_rumble"},
                                      {&A.pstatus, "PSTATUS"}, {&A.final_ptr, "FINAL_PTR"},
                                      {&A.xxx_dead_anim, "xxx_dead_anim"},
                                      {&A.dam_mult, "DAM_MULT"}, {&A.any_hits, "any_hits"},
                                      {&A.bonus_mess, "BONUS_MESS"}, {&A.firstatt_mess, "FIRSTATT_MESS"},
                                      {&A.vln_left_rope, "vln_left_rope"},
                                      {&A.vln_right_rope, "vln_right_rope"},
                                      {&A.vln_left_matedge, "vln_left_matedge"},
                                      {&A.vln_right_matedge, "vln_right_matedge"},
                                      {&A.vln_left_fence, "vln_left_fence"}, {&A.vln_right_fence, "vln_right_fence"}})
        *field = s(name);
    if (!error.empty() || !fill_commands(error)) return false;
    for (const auto &[addr, fn, name] :
         {std::tuple{spin_slam.child, &wait_spin_slam, "spin slam delay"},
          std::tuple{spin_slam.wake, &finish_spin_slam, "spin slam immobilize"},
          std::tuple{A.flung_run, &entry<finish_run>, "flung run"},
          std::tuple{A.animate_wrestler, &entry<animate_wrestler>, "animate_wrestler (C++)"},
          std::tuple{A.animate_wrestler1, &entry<animate_wrestler1>, "animate_wrestler1 (C++)"},
          std::tuple{A.animate_wrestler2, &entry<animate_wrestler2>, "animate_wrestler2 (C++)"},
          std::tuple{A.change_anim1, &entry<change_anim1>, "change_anim1 (C++)"},
          std::tuple{A.change_anim1a, &entry<change_anim1a>, "change_anim1a (C++)"},
          std::tuple{A.change_anim2, &entry<change_anim2>, "change_anim2 (C++)"},
          std::tuple{A.change_anim2a, &entry<change_anim2a>, "change_anim2a (C++)"},
          std::tuple{A.animate, &at_animate, "animate (C++)"},
          std::tuple{A.next_command, &at_next_command, "anim _next_command (C++)"},
          std::tuple{A.next_command1, &at_next_command1, "anim _next_command1 (C++)"}})
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return register_legacy_animation_run(s) && register_reference_animation_checks(s);
}

}  // namespace wwf::game
