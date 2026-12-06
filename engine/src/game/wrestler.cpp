// The wrestler process (WRESTLE.ASM wrestler_main), rewritten in plain C++.
//
// One process per wrestler (and the referee). It sets the wrestler up - its objects, palette, start position,
// animation - and then, every tick: works out where it stands (in the ring, collision boxes, confined to the ring or
// the floor), which way the closest opponent is, the drone's AI; sleeps; then reads the stick and buttons, moves,
// animates, collides, flips to face the opponent, and counts its timers down (button delay, safe time, meter delay,
// immobilized, fast walk, getting up - which hammering the buttons speeds up).
//
// Movement, AI, collision and animation share the wrestler's process data. Registers A8-A11
// retain local state across sleep. After update_newfacing, A10 points to the closest opponent.
#include "game/round_reset.h"
#include "game/drone_motion.h"
#include "game/match_roster.h"
#include "game/palette.h"
#include "game/held_controls.h"
#include "game/lifebar.h"
#include "game/move_dispatch.h"
#include <string>
#include <tuple>

#include "game/game.h"
#include "game/getup_meter.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include "game/fighter_motion.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;
namespace D = eq::display;
namespace N = eq::anim;
namespace R = eq::ring;
namespace S = eq::sys;

// Where things are (resolved once, at registration).
struct Addr {
    uint32_t match_timers, process_ptrs, wrestler_x, wrestler_y, wrestler_z, pcnt,
        match_time;
    uint32_t prcslp, calc_closest, calc_closest2, are_we_in_ring, confine_wrestler, confine_wrestler_fix1,
        confine_wrestler_fix2, keep_onscreen, wrestler_veladd,
        move_wrestler, overlap_collision;
    uint32_t shadow_p, first_image;
    uint32_t start, wake_first, wake_tick;  // the entry and the two places the process wakes at
} A;

// The controls' history (update_joystat).
struct Joy {
    uint32_t halt, round_tickcount, wrest_joystat, xflip_table, durations;
} J;

// Choosing the opponent (calc_closest).
struct Closest {
    uint32_t biased_range;
} CC;

// Moving (move_wrestler).
struct Moving {
    uint32_t in_finish_move, finish_completed, royal_rumble;
} MW;

// Keeping on the screen, moving (keep_onscreen, wrestler_veladd).
struct OnScreen {
    uint32_t pstatus, worldtlx, allow_offscrn;
} OS;

using native::Probe;
using native::hit;
Probe p_start("wrestler (C++): set up"), p_tick("wrestler (C++): a tick"), p_drone("wrestler (C++): a drone's AI"),
    p_kod("wrestler (C++): KO'd: a long sleep"), p_risk("wrestler (C++): risk counted down"),
    p_risk_over("wrestler (C++): taunt bonus over"), p_attach("wrestler (C++): kept attached"),
    p_noflip("wrestler (C++): no auto flip"), p_getup("wrestler (C++): getting up"),
    p_getup_end("wrestler (C++): getting up: the match is over"),
    p_getup_meter("wrestler (C++): getting up: too soon after the last meter"),
    p_press("wrestler (C++): getting up: presses speed it up"), p_up("wrestler (C++): up: dizziness cleared"),
    p_friction("wrestler (C++): friction"), p_unlink("wrestler (C++): a one-sided link broken"),
    p_joy_halt("wrestler (C++): controls: halted"), p_joy_flip("wrestler (C++): controls: facing left, flipped"),
    p_joy_stick("wrestler (C++): controls: a stick change recorded"),
    p_joy_button("wrestler (C++): controls: a button recorded"), p_presses("wrestler (C++): button presses counted"),
    p_autopin_count("wrestler (C++): opponents down: auto pin count"),
    p_autopin_drone("wrestler (C++): opponents down: a drone to pin"),
    p_special_queued("wrestler (C++): a queued special move"),
    p_onscreen_stop("wrestler (C++): two players: stopped at the screen's edge"),
    p_onscreen_run("wrestler (C++): two players: stopped at the screen's edge: no more running"),
    p_land("wrestler (C++): landed"), p_land_hit("wrestler (C++): landed: the animation waiting for it goes on"),
    p_gravity("wrestler (C++): gravity");

uint32_t field(gsp_t *c, uint32_t f) { return rd_word(c, c->r[A13] + f); }
void set_field(gsp_t *c, uint32_t f, uint32_t v) { wr_word(c, c->r[A13] + f, v); }
uint32_t field_long(gsp_t *c, uint32_t f) { return rd_long(c, c->r[A13] + f); }
void set_field_long(gsp_t *c, uint32_t f, uint32_t v) { wr_long(c, c->r[A13] + f, v); }
int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

// The scratch registers as the original's code leaves them: original code still runs after it, and some of it reads
// a register it did not set. (Goes when the code around is rewritten.)
void left_as(gsp_t *c, std::initializer_list<std::pair<int, uint32_t>> regs)
{
    for (const auto &[r, v] : regs) c->r[r] = v;
}

// The wrestler's place for the scroller: x, the ground's y (not below 0), z.
void update_positions(gsp_t *c)
{
    const auto fighter = c->r[A13], slot = fighter_word(c, c->r[A13], FighterWord::roster_slot);
    const auto position = fighter_position(c, fighter);
    const int32_t y = s32(fighter_word(c, c->r[A13], FighterWord::ground_height) << 16);
    store_camera_position(c, {A.wrestler_x, A.wrestler_y, A.wrestler_z}, slot,
                          {position.x, y < 0 ? 0u : static_cast<uint32_t>(y), position.z});
    const auto offset = slot * 32;
    const auto z_slot = gsp_add(c, A.wrestler_z, offset, 0);
    set_result_flags(c, position.z);
    left_as(c, {{A0, offset}, {A1, z_slot}, {A14, position.z}});
}

// Which way the closest opponent is (NEW_FACING_DIR). The opponent's process stays in A10.
void update_newfacing(gsp_t *c)
{
    const uint32_t opp = wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, c->r[A13], TargetField::slot));
    c->r[A10] = opp;
    const auto me = fighter_position(c, c->r[A13]), other = fighter_position(c, opp);
    const uint32_t z = s32(other.z) > s32(me.z) ? G::MOVE_DOWN : G::MOVE_UP;
    const uint32_t dir = (s32(other.x) > s32(me.x) ? G::MOVE_RIGHT : G::MOVE_LEFT) | z;
    set_fighter_word(c, c->r[A13], FighterWord::next_facing, dir);
    left_as(c, {{A0, dir}, {A1, z}, {A2, me.z}, {A3, other.z}});
}

// Friction (in modes that have it) takes the x speed toward 0, not past it.
template <bool Legacy = true>
void apply_friction(gsp_t *c, uint32_t fighter)
{
    const auto mode = fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode);
    const bool enabled = (mode & (1u << N::MODE_FRICTION_BIT)) != 0;
    if constexpr (Legacy) {
        set_result_flags(c, c->r[A0] = mode);
        c->z = !enabled;
    }
    if (!enabled) return;
    const auto friction = rd_word(c, fighter + P::OBJ_FRICTION);
    const auto speed = rd_long(c, fighter + P::OBJ_XVEL);
    if constexpr (Legacy) {
        c->r[A0] = friction;
        set_result_flags(c, c->r[A1] = speed);
    }
    if (!speed) return;
    hit(p_friction);
    const bool reverse = s32(speed) < 0;
    const auto next = reverse ? speed + friction : speed - friction;
    const bool stopped = reverse ? s32(next) >= 0 : s32(next) <= 0;
    const auto result = stopped ? 0 : next;
    wr_long(c, fighter + P::OBJ_XVEL, result);
    if constexpr (Legacy) {
        if (reverse) gsp_add(c, speed, friction, 0);
        else gsp_sub(c, speed, friction, 0);
        c->r[A1] = result;
        if (stopped) c->z = 1;
    }
}

void wrestler_friction(gsp_t *c) { apply_friction(c, Process(c).base); }

// A link (ATTACH_PROC) holds only while both wrestlers point at each other.
void update_links(gsp_t *c)
{
    const auto fighter = c->r[A13];
    const uint32_t other = c->r[A1] = grapple_partner(c, fighter);
    set_result_flags(c,other);
    if (!other) return;
    c->r[A0] = grapple_partner(c, other);
    if (!gsp_sub(c,c->r[A13],c->r[A0],0)) return;
    c->z = 1;
    hit(p_unlink);
    c->r[A0] = 0;
    set_grapple_partner(c, fighter, 0);
}

} // namespace

void init_joystat(gsp_t *c)
{
    wr_word(c, J.round_tickcount, 0);
    constexpr uint32_t entries = 16 * G::NUM_WRES;
    for (uint32_t i = 0; i < entries; ++i) wr_long(c, J.wrest_joystat + 32 * i, 0);
    left_as(c, {{A0, 0}, {A1, J.wrest_joystat + 32 * entries}, {A2, 0}});
    set_result_flags(c, entries);
}

void init_joy_dtime(gsp_t *c)
{
    constexpr uint32_t entries = 9 * G::NUM_WRES;
    for (uint32_t i = 0; i < entries; ++i) wr_word(c, J.durations + 16 * i, 0);
    left_as(c, {{A0, 0}, {A1, J.durations + 16 * entries}, {A2, 0}});
    set_result_flags(c, entries);
}

namespace {
// The controls' history for the secret moves: per wrestler the last 16 events (newest first), each a long of the
// round's tick (high word) and the stick (low 4 bits: up, down, toward, away - flipped when facing left; bits 10-11:
// the real left/right) plus at most one button (bits 4-8). An event is recorded when the stick changes, and for each
// button pressed this tick.
void record_control(gsp_t *c, uint32_t event)
{
    event |= rd_word(c, J.round_tickcount) << 16;
    const uint32_t list = J.wrest_joystat + fighter_word(c, c->r[A13], FighterWord::roster_slot) * 32 * 16;
    for (uint32_t k = 15; k > 0; k--) wr_long(c, list + 32 * k, rd_long(c, list + 32 * (k - 1)));
    wr_long(c, list, event);
    gsp_add(c, list + 15 * 32, 32, 0);  // last flag-setting instruction before the copy
    left_as(c, {{A0, list}, {A1, list + 32}, {A2, 0}, {A4, event}});
}

void update_joystat(gsp_t *c)
{
    set_result_flags(c, c->r[A0] = rd_word(c, J.halt));
    if (c->r[A0]) {
        hit(p_joy_halt);
        return;
    }
    uint32_t stick = field(c, P::STICK_VAL_CUR);
    const uint32_t real_lr = gsp_sll(c, stick & 0xC, 8);
    if ((fighter_word(c, c->r[A13], FighterWord::facing) >> G::MOVE_LEFT_BIT) & 1) {
        hit(p_joy_flip);
        stick = rd_word(c, J.xflip_table + 16 * stick);
    }
    const uint32_t now = c->r[A8] = real_lr | stick;  // A8: the process's local; the original leaves it so
    c->r[A0] = c->r[A13];
    { const Frame f(c); wres_get_stick_val_up(c); }
    c->r[A4] = c->r[A0];
    c->r[A0] = c->r[A13];
    { const Frame f(c); wres_get_stick_val_down(c); }
    c->r[A0] |= c->r[A4];
    if (c->r[A0] != 0) {
        c->r[A4] = now;
        if (now) {
            hit(p_joy_stick);
            record_control(c, now);
        }
    }
    c->r[A0] = c->r[A13];
    { const Frame f(c); wres_get_but_val_down(c); }
    const uint32_t buttons = c->r[A6] = c->r[A0];
    set_result_flags(c, buttons);
    if (!buttons) return;
    c->r[A6] = buttons << 4;
    for (uint32_t bit = 0x10; bit != 0x200; bit <<= 1) {
        c->r[A0] = c->r[A6] & bit;
        if (c->r[A0]) {
            hit(p_joy_button);
            record_control(c, c->r[A0] | now);
        }
    }
    left_as(c, {{A5, 0}, {A7, gsp_sll(c, 0x100, 1)}});
}

// How many times each button (punch, block, super punch, kick, super kick) has been pressed.
void count_button_presses(gsp_t *c)
{
    c->r[A0] = c->r[A13];
    { const Frame f(c); wres_get_but_val_down(c); }
    uint32_t buttons = c->r[A0];
    set_result_flags(c, buttons);
    if (!buttons) return;
    hit(p_presses);
    const uint32_t counts = c->r[A13] + P::PUNCHB_COUNT;
    for (uint32_t k = 0; k < 5; k++, buttons >>= 1)
        if (buttons & 1) wr_word(c, counts + 16 * k, c->r[A14] = rd_word(c, counts + 16 * k) + 1);
    left_as(c, {{A0, buttons}, {A1, 0}, {A2, gsp_add(c, counts + 16 * 4, 16, 0)}});
}

// Is wrestler `w` behind us (by x, against the way we face)? A wrestler level with us is on our left.
bool is_behind(gsp_t *c, uint32_t w)
{
    const bool on_right = s32(field(c, P::OBJ_XPOSINT) - rd_word(c, w + P::OBJ_XPOSINT)) < 0;
    const uint32_t facing = c->r[A14] = fighter_word(c, c->r[A13], FighterWord::facing);
    return on_right ? !((facing >> G::MOVE_RIGHT_BIT) & 1) : !((facing >> G::MOVE_LEFT_BIT) & 1);
}

// The opponent to face (CLOSEST_NUM) and how far he is (CLOSEST_DIST, _XDIST, _YDIST, _ZDIST). Not just the nearest:
// a live one before a dead one, a dead one before a zombie; and by a biased distance - doubled for one on the ground,
// tripled for one on the other side of the ropes, a quarter off for the one who hit us last and for the current
// target, nothing for the target of our combo, plus twice the z distance. A runner keeps a target ahead of him in the
// ring over anyone behind him.
// The registers are left as the original's (A8-A11 too: the process's locals).
void calc_closest(gsp_t *c)
{
    uint32_t a0 = fighter_word(c, c->r[A13], FighterWord::control_type), a3 = 0x7FFF, a7 = c->r[A7], a8 = c->r[A8], a9 = c->r[A9], a10 = 0, a14 = c->r[A14];
    const uint32_t x = field(c, P::OBJ_XPOSINT), z = field(c, P::OBJ_ZPOSINT), y = field(c, P::OBJ_YPOSINT);
    wr_word(c, CC.biased_range, 0x7FFF);
    gsp_sub(c,0,1,0);
    enum { kNone = -1, kDead = 0, kAlive = 1 };  // the current pick: none or a zombie, dead, alive
    int32_t pick = kNone;
    const auto abs_diff = [](uint32_t a, uint32_t b) {
        const int32_t d = s32(a - b);
        return static_cast<uint32_t>(d < 0 ? -d : d);
    };
    for (uint32_t i = 0; i < G::NUM_WRES; i++) {
        const uint32_t w = a10 = wrestler_at_slot(c, A.process_ptrs + 32 * i);
        set_result_flags(c,w);
        if (!w || !gsp_sub(c,w,c->r[A13],0)) continue;
        a7 = fighter_word(c, c->r[A13], FighterWord::team);
        a8 = fighter_word(c, w, FighterWord::team);
        if (!gsp_sub(c,a8,a7,0)) continue;  // a teammate
        a7 = abs_diff(rd_word(c, w + P::OBJ_XPOSINT), x);
        a8 = abs_diff(rd_word(c, w + P::OBJ_ZPOSINT), z);
        a9 = abs_diff(rd_word(c, w + P::OBJ_YPOSINT), y);
        c->r[A0] = a7*a7 + a8*a8 + a9*a9;
        square_root(c);
        const uint32_t dist = a0 = c->r[A0];
        uint32_t biased = dist;
        if (fighter_word(c, w, FighterWord::mode) == P::MODE_ONGROUND) biased <<= 1;
        if (field_long(c, P::WHOIHIT) == w) biased -= biased >> 2;
        if (fighter_word(c, w, FighterWord::ring_level) != fighter_word(c, c->r[A13], FighterWord::ring_level)) biased *= 3;
        if (fighter_target(c, c->r[A13], TargetField::slot) == fighter_word(c, w, FighterWord::roster_slot)) biased -= biased >> 2;
        if (field(c, P::COMBO_COUNT) && field_long(c, P::WHOIHIT) == w) biased = 0;
        biased += a8 << 1;
        // running: skip one behind us while the current target is ahead of us and in the ring
        if (!gsp_sub(c,fighter_word(c, c->r[A13], FighterWord::mode),P::MODE_RUNNING,0) && pick != kNone) {
            const uint32_t target = wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, c->r[A13], TargetField::slot));
            if (is_behind(c, w) && !is_behind(c, target) && fighter_word(c, target, FighterWord::ring_level) == 0) {
                a14 = 0;
                gsp_add(c, 32 * fighter_target(c, c->r[A13], TargetField::slot), A.process_ptrs, 0);
                set_result_flags(c,x);
                continue;
            }
        }
        // (a14: the last thing the original read into it)
        bool compare;
        if (gsp_sub(c,a14 = fighter_word(c, w, FighterWord::mode),P::MODE_DEAD,0)) {  // alive: before a dead one or a zombie
            compare = pick == kAlive;
            pick = kAlive;
        } else if (((a14 = rd_word(c, w + P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1) {  // a zombie: only if none yet
            if (pick != kNone) { set_result_flags(c,x); continue; }
            compare = true;
        } else {  // dead: before a zombie
            if (pick == kAlive) { set_result_flags(c,x); continue; }
            compare = pick == kDead;
            pick = kDead;
        }
        if (compare) {
            gsp_sub(c,biased,a14 = rd_word(c,CC.biased_range),0);
            if (static_cast<int32_t>(biased) > static_cast<int32_t>(a14)) { set_result_flags(c,x); continue; }
        }
        wr_word(c, CC.biased_range, biased);
        a3 = dist;
        a14 = fighter_word(c, w, FighterWord::roster_slot);
        set_fighter_target(c, c->r[A13], dist, {a7, a9, a8}, a14);
        set_result_flags(c,x);
    }
    left_as(c, {{A0, a0}, {A1, 0}, {A2, A.process_ptrs + 32 * G::NUM_WRES}, {A3, a3}, {A4, x}, {A5, z}, {A6, y},
                {A7, a7}, {A8, a8}, {A9, a9}, {A10, a10}, {A11, static_cast<uint32_t>(pick)}, {A14, a14}});
}

// Every fourth tick (each wrestler on its own), or at once when the current target is dead.
void calc_closest2(gsp_t *c)
{
    c->r[A14] = rd_word(c, wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, c->r[A13], TargetField::slot)) + P::PLYRMODE);
    if (c->r[A14] != P::MODE_DEAD) {
        c->r[A0] = fighter_word(c, c->r[A13], FighterWord::roster_slot) & 3;
        c->r[A1] = rd_word(c, A.pcnt) & 3;
        if (gsp_sub(c,c->r[A1],c->r[A0],0)) return;
    }
    calc_closest(c);
}

// A human whose opponents are all down (not pinned yet, none a zombie, nobody bucking) for three seconds becomes a
// drone - to make the pin - once its animation can be interrupted. Not during a finishing move nor in the rumble.
void auto_pin_check(gsp_t *c)
{
    auto &r = c->r;
    for (auto gate : {MW.in_finish_move,MW.finish_completed,MW.royal_rumble}) {
        set_result_flags(c,r[A14] = rd_word(c,gate));
        if (r[A14]) return;
    }
    const auto mode = r[A0] = opponent_mode(c, r[A13]);
    bool down = !gsp_sub(c,mode,P::MODE_DEAD,0);
    if (down) {
        set_result_flags(c,r[A14] = field(c,P::STATUS_FLAGS));
        const bool pinned = (r[A14] & (1u << P::B_DID_PIN)) != 0;
        c->z = !pinned;
        if (pinned) return;
        const auto opponent = r[A0] = opponent_process(c, r[A13]);
        set_result_flags(c,r[A14] = rd_word(c,opponent+P::STATUS_FLAGS));
        down = c->z = !(r[A14] & (1u << P::B_ZOMBIE));
    }
    if (!down) {
        set_field(c,P::AUTO_PIN_CNTDOWN,r[A14] = 0);
        c->z = 1;
        return;
    }
    if (wrestler_bucking(c)) return;
    hit(p_autopin_count);
    r[A14] = gsp_add(c,field(c,P::AUTO_PIN_CNTDOWN),1,0);
    set_field(c,P::AUTO_PIN_CNTDOWN,r[A14]);
    gsp_sub(c,r[A14],3*D::TSEC,0);
    if (static_cast<int32_t>(r[A14]) < static_cast<int32_t>(3*D::TSEC)) return;
    set_result_flags(c,r[A14] = field(c,P::ANIMODE));
    const bool uninterruptible = ((r[A14] >> N::MODE_UNINT_BIT) & 1) != 0;
    c->z = !uninterruptible;
    if (uninterruptible) return;
    hit(p_autopin_drone);
    set_fighter_word(c, c->r[A13], FighterWord::control_type, r[A14] = P::PTYPE_DRONE);
    set_result_flags(c,r[A14]);
}

// The wrestler's own moves (move_<name>, per wrestler), or a special move a watchdog has queued.
void move_wrestler(gsp_t *c)
{
    set_result_flags(c,c->r[A0] = rd_word(c,J.halt));
    if (c->r[A0]) return;
    set_result_flags(c,c->r[A0] = field_long(c,P::SPECIAL_MOVE_ADDR));
    if (c->r[A0]) {
        hit(p_special_queued);
        if (!call_cpp<change_anim1a>(c)) return;
        c->z = 1;
        set_field_long(c, P::SPECIAL_MOVE_ADDR, c->r[A14] = 0);
        return;
    }
    { const Frame f(c); auto_pin_check(c); }
    if (c->stop) return;
    const auto character = fighter_word(c, c->r[A13], FighterWord::character);
    call_cpp<execute_fighter_move>(c, {}, 1, character);
}

// Two humans, one of them outside the ring: neither may walk off the screen (185 pixels either side of its middle).
// One at the edge, moving out, stops - and stops running. allow_offscrn: ticks the check is off.
// The registers are the original's: A9-A11 (the process's locals) too.
void keep_onscreen(gsp_t *c)
{
    if ((c->r[A14] = rd_word(c, OS.pstatus)) != 3) return;
    constexpr uint32_t kHalfWidth = 185;
    const uint32_t middle = rd_word(c, OS.worldtlx + 16) + 200;
    const int32_t left = s32(middle - kHalfWidth), right = s32(middle + kHalfWidth);
    c->r[A0] = static_cast<uint32_t>(left);
    c->r[A1] = static_cast<uint32_t>(right);
    const uint32_t players[2] = {c->r[A10] = wrestler_at_slot(c, A.process_ptrs), c->r[A11] = wrestler_at_slot(c, A.process_ptrs + 32)};
    if ((c->r[A14] = rd_word(c, OS.allow_offscrn)) != 0) {
        wr_word(c, OS.allow_offscrn, --c->r[A14]);
        if (c->r[A14] != 0) return;
    }
    if ((c->r[A14] = rd_word(c, players[0] + P::INRING)) == 0 && (c->r[A14] = rd_word(c, players[1] + P::INRING)) == 0)
        return;  // both in the ring
    for (const uint32_t w : players) {
        const Frame check(c);  // the original's #do_check
        c->r[A9] = w;
        const int32_t x = s32(c->r[A14] = rd_word(c, w + P::OBJ_XPOSINT));
        const bool past_left = x <= left, past_right = x >= right;
        if (!past_left && !past_right) continue;
        const int32_t v = s32(c->r[A14] = rd_long(c, w + P::OBJ_XVEL));
        if (v == 0 || (past_left ? v > 0 : v < 0)) continue;  // moving back on
        if ((c->r[A14] = rd_word(c, w + P::CLIMBING_THRU)) != 0) continue;
        hit(p_onscreen_stop);
        wr_long(c, w + P::OBJ_XVEL, c->r[A14] = 0);
        if ((c->r[A14] = fighter_word(c, w, FighterWord::mode)) != P::MODE_RUNNING) continue;
        hit(p_onscreen_run);
        set_fighter_word(c, w, FighterWord::mode, c->r[A14] = P::MODE_NORMAL);
        fighter_track(c, w, FighterTrack::main).write(TrackWord::mode, P::MODE_NORMAL);
        if (!call_cpp<hide_other_getup_meter>(c)) return;
    }
}

}  // namespace

// The wrestler moves by its velocity. Below the ground it lands (the y speed gone; an animation waiting for the hit
// goes on) - unless it is linked both ways and a ghost (MODE_GHOST), or (linked) moving up. The ground's height
// A linked ghost can pass below the floor. Other wrestlers land at the
// ground height and accelerate down to the terminal velocity in the air.
template <bool Legacy>
void integrate_velocity(gsp_t *c, uint32_t fighter)
{
    const auto publish = [c](Reg reg, uint32_t value) {
        if constexpr (Legacy) c->r[reg] = value;
        return value;
    };
    if (publish(A0, rd_word(c, J.halt))) return;
    const auto word = [c, fighter](uint32_t field) { return rd_word(c, fighter + field); };
    const auto value = [c, fighter](uint32_t field) { return rd_long(c, fighter + field); };
    const auto move = [&](uint32_t position, uint32_t velocity) {
        const auto amount = publish(A1, value(velocity));
        wr_long(c, fighter + position, publish(A0, value(position) + amount));
    };
    const auto linked_ghost = [&] {
        const auto partner = publish(A14, grapple_partner(c, fighter));
        if (!partner || !publish(A14, grapple_partner(c, partner))) return false;
        return ((publish(A14, value(P::ANIMODE)) >> N::MODE_GHOST_BIT) & 1u) != 0;
    };
    move(P::OBJ_XPOS, P::OBJ_XVEL);
    const auto ground = publish(A2, word(P::GROUND_Y) << 16);
    const auto velocity_y = publish(A1, value(P::OBJ_YVEL));
    int32_t above = s32(value(P::OBJ_YPOS) - ground + velocity_y);
    if (above < 0) {
        const auto partner = publish(A14, grapple_partner(c, fighter));
        const bool linked = partner && publish(A14, grapple_partner(c, partner)) == fighter;
        const bool ghost = linked && ((publish(A14, value(P::ANIMODE)) >> N::MODE_GHOST_BIT) & 1);
        if (!ghost) {
            above = 0;
            if (!linked || s32(velocity_y) < 0) {
                hit(p_land);
                if ((publish(A14, word(P::ANIMODE)) >> N::MODE_WAITHITOPP_BIT) & 1) {
                    hit(p_land_hit);
                    fighter_track(c, fighter, FighterTrack::main).write(TrackWord::ticks, publish(A14, 1));
                }
                wr_long(c, fighter + P::OBJ_YVEL, 0);
            }
        }
    }
    wr_long(c, fighter + P::OBJ_YPOS, publish(A0, static_cast<uint32_t>(above) + ground));
    if constexpr (Legacy) {
        const Frame f(c);
        calc_ground_y(c);
    } else {
        update_wrestler_ground(c, fighter);
    }
    const auto height = publish(A0, value(P::OBJ_YPOS));
    const auto floor = publish(A2, word(P::GROUND_Y) << 16);
    if (s32(floor) >= s32(height) && !linked_ghost())
        wr_long(c, fighter + P::OBJ_YPOS, publish(A0, floor));
    move(P::OBJ_ZPOS, P::OBJ_ZVEL);
    if ((publish(A0, word(P::ANIMODE)) >> N::MODE_NOGRAVITY_BIT) & 1) return;
    publish(A0, floor);
    if (floor == publish(A1, value(P::OBJ_YPOS))) return;
    hit(p_gravity);
    constexpr int32_t kMaxYvel = -0x1000000;
    const auto gravity = publish(A14, value(P::OBJ_GRAVITY));
    const auto speed = s32(value(P::OBJ_YVEL) - gravity);
    wr_long(c, fighter + P::OBJ_YVEL, publish(A0, speed < kMaxYvel ? kMaxYvel : speed));
}

void wrestler_veladd(gsp_t *c) { integrate_velocity<true>(c, Process(c).base); }
void integrate_wrestler_velocity(gsp_t *c, uint32_t fighter) { integrate_velocity<false>(c, fighter); }

namespace {
// Its native entry: PROGRESS.ASM and reset_for_round2 call it too.
int wrestler_veladd_entry(gsp_t *c)
{
    wrestler_veladd(c);
    return c->stop ? 1 : returns(c);
}

void count_down(gsp_t *c, uint32_t f)
{
    c->r[A0] = field(c, f);
    if (c->r[A0]) set_field(c, f, --c->r[A0]);
}

}  // namespace

// Getting up (GETUP_TIME): over when the clock has run out or a meter was up too recently; else a tick less, three
// less on a tick with a button or the stick pressed (or the one after it). Up: no more dizziness, buttons held off.
void update_getup_timer(gsp_t *c)
{
    const int32_t getup = s32(c->r[A0] = fighter_word(c, c->r[A13], FighterWord::getup_time));
    if (getup == 0) return;
    hit(p_getup);
    if ((c->r[A14] = rd_long(c, A.match_time)) == 0) {
        hit(p_getup_end);
        set_fighter_word(c, c->r[A13], FighterWord::getup_time, c->r[A0] = 0);
        return;
    }
    if ((c->r[A14] = field(c, P::DELAY_METER)) != 0) {
        hit(p_getup_meter);
        set_fighter_word(c, c->r[A13], FighterWord::getup_time, c->r[A0] = 0);
        return;
    }
    int32_t left = getup - 1;
    set_fighter_word(c, c->r[A13], FighterWord::getup_time, c->r[A0] = static_cast<uint32_t>(left));
    if (left != 0) {
        c->r[A0] = c->r[A13];
        { const Frame frame(c); wres_get_but_val_down(c); }
        c->r[A2] = c->r[A0];
        c->r[A0] = c->r[A13];
        { const Frame frame(c); wres_get_stick_val_down(c); }
        c->r[A0] |= c->r[A2];
        const bool pressed = c->r[A0] != 0;
        const uint32_t flags = c->r[A1] = field(c, P::STATUS_FLAGS);
        c->r[A14] = pressed ? flags | P::M_PRESS_LAST : flags & ~P::M_PRESS_LAST;
        set_field(c, P::STATUS_FLAGS, c->r[A14]);
        if (!pressed && !((flags >> P::B_PRESS_LAST) & 1)) return;
        hit(p_press);
        left = s32(fighter_word(c, c->r[A13], FighterWord::getup_time)) - 3;
        if (left < 0) left = 0;
        set_fighter_word(c, c->r[A13], FighterWord::getup_time, c->r[A14] = static_cast<uint32_t>(left));
        if (left > 0) return;
    }
    hit(p_up);
    set_fighter_word(c, c->r[A13], FighterWord::dizzy, 0);
    set_field(c, P::STARS_FLAG, 0);
    set_field(c, P::DELAY_BUTNS, c->r[A0] = 40);
}

namespace {
// The tick up to the sleep: where the wrestler stands, the opponent's direction, the AI; then the sleep (a KO'd
// wrestler sleeps until something wakes it).
int before_sleep(gsp_t *c)
{
    hit(p_tick);
    {
        const Frame f(c);
        if (!update_ring_out(c, Process(c).base)) return 1;
    }
    if (c->stop) return 1;
    rebuild_collision_box(c, Process(c).base);
    {
        const Frame f(c);
        if (!update_wrestler_bounds(c, Process(c).base)) return 1;
    }
    if (c->stop) return 1;
    // confined twice a tick: the second's blocked directions get the first's too (the original's fix)
    c->r[A0] = fighter_word(c, c->r[A13], FighterWord::allowed_directions);
    c->r[A1] = fighter_word(c, c->r[A13], FighterWord::temporary_directions) | c->r[A0];
    set_fighter_word(c, c->r[A13], FighterWord::allowed_directions, c->r[A1]);
    update_newfacing(c);
    update_positions(c);
    if ((c->r[A0] = fighter_word(c, c->r[A13], FighterWord::control_type)) != 0 && !(((c->r[A14] = field(c, P::STATUS_FLAGS)) >> P::B_ZOMBIE) & 1)) {
        hit(p_drone);
        if (!advance_drone_tick(c, c->r[A13], 1)) return 1;  // the game calls it without the return word
    }
    const bool kod = (field(c, P::STATUS_FLAGS) >> P::B_KOD) & 1;
    if (kod) hit(p_kod);
    return sleep(c, A.prcslp, kod ? 0x7FFF : 1, A.wake_tick);
}

// After the sleep: the taunt bonus, the controls, movement, animation, collisions, facing, the timers.
void after_sleep(gsp_t *c)
{
    if (const uint32_t risk = c->r[A0] = field(c, P::RISK)) {
        hit(p_risk);
        const uint32_t left = risk - 1;
        set_field(c, P::RISK, (left & 0x7FFF) ? left : 0);  // only the count (low 15 bits) left: the bonus is over
        if (!(left & 0x7FFF)) hit(p_risk_over);
        c->r[A0] = left & 0x7FFF;
    }
    { const Frame f(c); update_joystat(c); }
    { const Frame f(c); count_button_presses(c); }
    {
        const Frame f(c);
        keep_onscreen(c);
    }
    if (c->stop) return;
    integrate_wrestler_velocity(c, Process(c).base);
    if (c->stop) return;
    apply_friction<false>(c, Process(c).base);
    if (!call_cpp<animate_wrestler>(c)) return;
    rebuild_collision_box(c, Process(c).base);
    {
        const Frame f(c);
        if (!update_wrestler_bounds(c, Process(c).base)) return;
    }
    if (c->stop) return;
    set_fighter_word(c, c->r[A13], FighterWord::temporary_directions, fighter_word(c, c->r[A13], FighterWord::allowed_directions));
    calc_closest2(c);
    if (c->stop) return;
    { const Frame f(c); move_wrestler(c); }
    if (c->stop) return;
    update_links(c);
    const auto fighter = Process(c).base;
    rebuild_collision_box(c, fighter);
    separate_colliding_wrestler(c, fighter);
    if (((c->r[A0] = field(c, P::ANIMODE)) >> N::MODE_KEEPATTACHED_BIT) & 1) {
        hit(p_attach);
        update_held_wrestler(c, c->r[A13]);
    }
    if (!(((c->r[A0] = field(c, P::ANIMODE)) >> N::MODE_NOAUTOFLIP_BIT) & 1)) {
        c->r[A0] = c->r[A13];
        Frame frame(c);
        set_wrestler_xflip(c);
    } else {
        hit(p_noflip);
    }
    update_joy_dtime(c);
    for (uint32_t f : {P::DELAY_BUTNS, P::SAFE_TIME, P::DELAY_METER, P::IMMOBILIZE_TIME}) count_down(c, f);
    c->r[A0] = field(c, P::WALK_FAST);
    if (s32(c->r[A0]) > 0) set_field(c, P::WALK_FAST, --c->r[A0]);  // < 0: for good
    update_getup_timer(c);
}

// The process starts (A8: the player type, A9: the side, A10: the player number, A11: the wrestler).
int start(gsp_t *c)
{
    hit(p_start);
    set_fighter_word(c, c->r[A13], FighterWord::control_type, c->r[A8]);
    set_fighter_word(c, c->r[A13], FighterWord::team, c->r[A9]);
    set_fighter_word(c, c->r[A13], FighterWord::roster_slot, c->r[A10]);
    set_fighter_word(c, c->r[A13], FighterWord::character, c->r[A11]);
    if (s32(c->r[A10]) < 2) wr_long(c, A.match_timers + 32 * c->r[A10], 0);  // the players' (not drones')
    set_field(c, P::OBJ_PRIORITY, 112);
    // the start position, OBJ_BASE (A10: the end of its object list), the default animation
    if (!call_cpp<place_starting_wrestler>(c) || !call_cpp<choose_wrestler_palette>(c)) return 1;  // the palette: B0
    // the pieces (MAX_PIECES objects, listed from the end: priorities reversed), then the attack image's
    c->r[A1] = 0;
    c->r[A2] = A.first_image;
    c->r[A3] = 110;
    c->r[A4] = S::DMAWNZ | D::M_3D;
    set_field(c, P::OBJ_CONTROL, c->r[A4]);
    c->r[A5] = G::CLSPLYR | G::TYPPLYR;
    c->r[A6] = c->r[A7] = 0;
    for (c->r[A9] = G::MAX_PIECES; c->r[A9] != 0; c->r[A9]--) {
        const uint32_t pal = c->r[B0];
        if (!call_cpp<begin_palette_object>(c)) return 1;
        c->r[B0] = pal;
        c->r[A10] -= 32;
        wr_long(c, c->r[A10], c->r[A8]);
    }
    if (!call_cpp<begin_palette_object>(c)) return 1;
    set_field_long(c, P::ATTIMG_IMG, c->r[A8]);
    for (uint32_t f : {P::ATTIMG_CUR_FRAME, P::ATTIMG_LAST_FRAME}) set_field_long(c, f, 0);
    for (uint32_t f : {P::GETUP_TIME, P::COMBO_COUNT, P::COMBO_START, P::OUTSIDE_ALONE}) set_field(c, f, 0);
    for (uint32_t f : {P::SPECIAL_MOVE_ADDR, P::LAST_HIT_TIME, P::LAST_FLING_ATTEMPT, P::HIT_GATE_TIME,
                       P::LAST_HEADHOLD, P::LAST_FLING, P::LAST_SPUNCH, P::LAST_SKICK})
        set_field_long(c, f, 0);
    set_field(c, P::CONSECUTIVE_HITS, 0);
    set_field_long(c, P::LAST_DAMAGE, 0);
    set_field(c, P::DAMAGE_GIVEN, 0);
    set_field(c, P::DELAY_METER, 8 * 60);
    // the wrestler's palette (the attack image got it), the shadow's (the first object)
    const uint32_t pal = rd_word(c, c->r[A8] + D::OPAL);
    set_field(c, P::OBJ_PAL, pal);
    set_field(c, P::MY_PAL, pal);
    const auto shadow_color = load_palette_color(c, A.shadow_p);
    c->r[A8] = rd_long(c, field_long(c, P::OBJ_BASE));
    wr_word(c, c->r[A8] + D::OPAL, shadow_color);
    set_fighter_word(c, c->r[A13], FighterWord::ground_height, R::MAT_Y);
    for (uint32_t f : {P::ATTACK_TIME, P::INRING, P::COMBO_START, P::COMBO_COUNT}) set_field(c, f, 0);
    for (uint32_t f : {P::OBJ_XVEL, P::OBJ_YVEL, P::OBJ_ZVEL, P::SHADTRAIL_PROC}) set_field_long(c, f, 0);
    set_field(c, P::I_WILL_DIE, 0);
    set_field_long(c, P::STATUS_FLAGS, 0);
    for (uint32_t f : {P::BUT_VAL_CUR, P::BUT_VAL_DOWN, P::BUT_VAL_UP, P::STICK_VAL_CUR, P::STICK_VAL_DOWN,
                       P::STICK_VAL_UP, P::STICK_REL_CUR, P::STICK_REL_NEW})
        set_field(c, f, 0);
    c->r[A0] = 0;
    if (!call_cpp<init_wrestler_animation>(c)) return 1;
    set_field(c, P::FOOT_PCNT, rd_word(c, A.pcnt));
    if (!call_cpp<init_special_moves>(c)) return 1;
    rebuild_collision_box(c, Process(c).base);
    if (!call_cpp<calculate_drone_skill>(c, {}, 1, c->r[A13], 0u)) return 1;
    return sleep(c, A.prcslp, 1, A.wake_first);
}

// The first tick: the closest opponent first.
int first(gsp_t *c)
{
    calc_closest(c);
    if (c->stop) return 1;
    return before_sleep(c);
}

int tick(gsp_t *c)
{
    after_sleep(c);
    if (c->stop) return 1;
    return before_sleep(c);
}

}  // namespace

bool refresh_round_wrestler(gsp_t *c)
{
    // The second pass has to update all opponents and hitboxes after both teams have been placed.
    const auto confine = +[](gsp_t *cpu) { confine_wrestler(cpu); };
    for (auto action : {calc_closest, set_collision_boxes, confine, update_positions,
                        update_joystat, count_button_presses, wrestler_veladd, wrestler_friction,
                        set_collision_boxes, confine, calc_closest, move_wrestler}) {
        const Frame f(c);
        action(c);
        if (c->stop) return false;
    }
    if (!call_cpp<init_wrestler_animation>(c)) return false;
    for (auto action : {update_links, set_collision_boxes, overlap_collision}) {
        const Frame f(c);
        action(c);
        if (c->stop) return false;
    }
    c->r[A0] = c->r[A13];
    { const Frame f(c); set_wrestler_xflip(c); }
    { const Frame f(c); update_joy_dtime(c); }
    return call_cpp<calculate_drone_skill>(c, {}, 1, c->r[A13], 0u);
}

bool register_wrestler(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_round_reset(s);
    bind_animation_geometry(s);
    bind_match_roster(s);
    bind_getup_control(s);
    bind_input_durations(s);
    bind_held_controls(s);
    bind_ground_height(s);
    bind_life_data(s);
    bind_palette_allocation(s);
    bind_object_lists(s);
    A = {s("MATCH_TIMERS"), s("process_ptrs"), s("wrestler_x"), s("wrestler_y"), s("wrestler_z"), s("PCNT"), s("match_time"),
         s("PRCSLP"), s("calc_closest"), s("calc_closest2"),
         s("ARE_WE_IN_RING"), s("confine_wrestler"), s("confine_wrestler_fix1"), s("confine_wrestler_fix2"),
         s("keep_onscreen"), s("wrestler_veladd"),
         s("move_wrestler"), s("overlap_collision"),
         s("shadow_p"), s("D2ST2B03"),
         s("wrestler_main"), 0, 0};
    J = {s("HALT"), s("round_tickcount"), s("wrest_joystat"), s("__blk555#xflip_table"), s("up_dtime1")};
    CC = {s("__blk524#biased_range")};
    OS = {s("PSTATUS"), s("WORLDTLX"), s("allow_offscrn")};
    MW = {s("in_finish_move"), s("finish_completed"), s("royal_rumble")};
    bind_input_direction(s);
    if (!error.empty()) return false;
    for (const auto &[name, fn] : {
             std::pair{"update_positions", +[](gsp_t *c) { update_positions(c); return c->stop ? 1 : returns(c); }},
             std::pair{"update_links", +[](gsp_t *c) { update_links(c); return c->stop ? 1 : returns(c); }},
             std::pair{"calc_closest", +[](gsp_t *c) { calc_closest(c); return c->stop ? 1 : returns(c); }},
             std::pair{"calc_closest2", +[](gsp_t *c) { calc_closest2(c); return c->stop ? 1 : returns(c); }},
             std::pair{"get_leap", +[](gsp_t *c) { choose_leap(c); return returns(c); }},
             std::pair{"move_wrestler", +[](gsp_t *c) { move_wrestler(c); return c->stop ? 1 : returns(c); }},
             std::pair{"auto_pin_check", +[](gsp_t *c) { auto_pin_check(c); return c->stop ? 1 : returns(c); }},
             std::pair{"wrestler_friction", +[](gsp_t *c) { wrestler_friction(c); return c->stop ? 1 : returns(c); }},
             std::pair{"init_joystat", +[](gsp_t *c) { init_joystat(c); return returns(c); }},
             std::pair{"init_joy_dtime", +[](gsp_t *c) { init_joy_dtime(c); return returns(c); }},
             std::pair{"update_joystat", +[](gsp_t *c) { update_joystat(c); return returns(c); }},
             std::pair{"count_button_presses", +[](gsp_t *c) { count_button_presses(c); return returns(c); }}}) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    // where the process wakes: after SLEEPK 1, before CALLR calc_closest (32 bits) and #loop; after #slp's
    // SLEEPR a0 (MOVE 16 + CALLA 48). natives.txt lists both, the natives_registered test checks they are entries.
    const uint32_t loop = s("__blk418#loop"), slp = s("__blk418#slp");
    if (!error.empty()) return false;
    A.wake_first = loop - 0x20;
    A.wake_tick = slp + 0x40;
    for (const auto &[addr, fn, name] : {std::tuple{A.start, &start, "wrestler (C++)"},
                                         std::tuple{A.wake_first, &first, "wrestler (C++): first tick"},
                                         std::tuple{A.wake_tick, &tick, "wrestler (C++): tick"},
                                         std::tuple{A.keep_onscreen, +[](gsp_t *c) { keep_onscreen(c); return returns(c); }, "keep_onscreen (C++)"},
                                         std::tuple{A.wrestler_veladd, &wrestler_veladd_entry, "wrestler_veladd (C++)"}})
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    return true;
}

}  // namespace wwf::game
