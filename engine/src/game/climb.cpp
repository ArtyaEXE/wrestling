// Movement across the ring ropes and onto a turnbuckle.
#include "game/fighter_motion.h"
#include "game/climb_state.h"
#include "game/ropes.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace climb_state {
Corner A;
Entrances entrances;
Exits exits;
native::Probe p_corner("climb (C++): up into a top corner"), p_taken("climb (C++): that side is taken"),
    p_climbs("climb (C++): climbs"), p_turn("climb (C++): turns first"), p_climb("climb (C++): #climb"),
    outside("any_opp_outside: yes"), inside("any_opp_outside: no"), held("rope exit: held long enough"),
    climbed("rope exit: started"), turned("rope exit: turn first"), zombie("rope exit: zombie roll"),
    enter("rope entry: climb"), turn_in("rope entry: turn first"), escape("turnbuckle: outside opponent");
}

namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace R = eq::ring;
using namespace climb_state;
using native::hit;

int32_t coordinate(gsp_t *c, uint32_t address)
{
    return static_cast<int16_t>(read_raw(c, address, 16));
}

bool within(int32_t value, int32_t center, int32_t distance)
{
    return center - distance <= value && value <= center + distance;
}

bool can_interrupt(gsp_t *c, uint32_t fighter)
{
    return !(fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode) & (1u << eq::anim::MODE_UNINT_BIT));
}

RingLineSample sample_side(gsp_t *c, uint32_t fighter, uint32_t line)
{
    return sample_ring_line(c, line, rd_word(c, fighter + P::OBJ_ZPOSINT));
}

void set_living_mode(gsp_t *c, uint32_t fighter, uint32_t mode)
{
    if (fighter_word(c, fighter, FighterWord::mode) != P::MODE_DEAD)
        set_fighter_word(c, fighter, FighterWord::mode, mode);
}

bool start_climb_animation(gsp_t *c, uint32_t fighter, uint32_t script)
{
    // The original caller and the animation change each have one return word.
    return start_fighter_animation(c, fighter, script, AnimationStart::restart, nullptr, 2);
}

uint32_t script_for(gsp_t *c, uint32_t fighter, uint32_t table)
{
    return rd_long(c, table + 32 * fighter_word(c, fighter, FighterWord::character));
}

bool climb_with_script(gsp_t *c, uint32_t fighter, uint32_t script, bool side)
{
    if (!start_climb_animation(c, fighter, script)) return false;
    if (side) set_living_mode(c, fighter, P::MODE_NORMAL);
    wr_word(c, fighter + P::CLIMBING_THRU, side ? 1 : 2);
    return true;
}

bool turn_before_climbing(gsp_t *c, uint32_t fighter, uint32_t direction, FighterAnimationExit next)
{
    const auto script = rotate_fighter_toward(c, fighter, direction);
    if (!start_climb_animation(c, fighter, script)) return false;
    schedule_fighter_animation_exit(c, fighter, next);
    set_living_mode(c, fighter, P::MODE_WAITANIM);
    return true;
}

bool hold_direction(gsp_t *c, uint32_t fighter)
{
    constexpr int32_t required_ticks = 21;
    const auto previous = coordinate(c, fighter + P::CLIMB_LAST);
    const auto now = coordinate(c, exits.pcnt);
    if (previous == now) return false;
    wr_word(c, fighter + P::CLIMB_LAST, now);
    if (previous + 1 != now) {
        wr_word(c, fighter + P::CLIMB_START, now);
        return false;
    }
    if (now - coordinate(c, fighter + P::CLIMB_START) < required_ticks) return false;
    hit(held);
    return true;
}

uint32_t slot_after_outside_opponent(gsp_t *c, uint32_t fighter)
{
    const auto team = fighter_word(c, fighter, FighterWord::team);
    auto row = A.process_ptrs;
    for (unsigned index = 0; index < G::NUM_WRES; ++index, row += 32) {
        const auto opponent = wrestler_at_slot(c, row);
        if (opponent && fighter_word(c, opponent, FighterWord::team) != team &&
            fighter_word(c, opponent, FighterWord::mode) != P::MODE_DEAD && fighter_word(c, opponent, FighterWord::ring_level)) {
            hit(outside);
            return row + 32;
        }
    }
    hit(inside);
    return 0;
}

bool start_exit(gsp_t *c, uint32_t fighter, ExitRope rope)
{
    hit(climbed);
    const bool side = rope == ExitRope::side;
    const auto table = side ? exits.side : (rope == ExitRope::top ? exits.top : exits.bottom);
    return climb_with_script(c, fighter, script_for(c, fighter, table), side);
}

bool start_side_entrance(gsp_t *c, uint32_t fighter)
{
    return climb_with_script(c, fighter, script_for(c, fighter, entrances.side), true);
}

RopeCrossingResult enter_side(gsp_t *c, uint32_t fighter, uint32_t mode)
{
    const bool left = coordinate(c, fighter + P::OBJ_XPOSINT) < int(R::RING_X_CENTER);
    const auto face = left ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
    const RopeCrossingResult declined{face, true};
    const bool running = mode == P::MODE_RUNNING;
    if (running) {
        if (fighter_word(c, fighter, FighterWord::getup_time)) return declined;
    } else if (!can_interrupt(c, fighter) || mode == P::MODE_HEADHELD || mode == P::MODE_HEADHOLD ||
               mode == P::MODE_INAIR || mode == P::MODE_INAIR2) {
        return declined;
    }
    const auto edge = sample_side(c, fighter, left ? entrances.left_edge : entrances.right_edge).x;
    const auto contact = coordinate(c, fighter + (left ? P::OBJ_COLLX2 : P::OBJ_COLLX1));
    if (!within(contact, static_cast<int32_t>(edge), 10) ||
        !(fighter_word(c, fighter, FighterWord::move_direction) & (left ? G::MOVE_RIGHT : G::MOVE_LEFT)))
        return declined;
    if (!hold_direction(c, fighter) && !running && !rd_word(c, fighter + P::BUT_VAL_CUR)) return declined;

    hit(enter);
    if (fighter_word(c, fighter, FighterWord::facing) == face) return {face, start_side_entrance(c, fighter)};
    hit(turn_in);
    if (!turn_before_climbing(c, fighter, face, FighterAnimationExit::enter_ring)) return {face, false};
    wr_word(c, fighter + P::CLIMBING_THRU, 1);
    return declined;
}

RopeCrossingResult enter_ring(gsp_t *c, uint32_t fighter, ExitRope rope, uint32_t blocked)
{
    const RopeCrossingResult declined{blocked, true};
    const bool side = rope == ExitRope::side, top = rope == ExitRope::top;
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (mode == P::MODE_ATTACHED || mode == P::MODE_DEAD || mode == P::MODE_OPPOVERHEAD ||
        (!side && (mode == P::MODE_RUNNING || mode == P::MODE_INAIR || mode == P::MODE_INAIR2)) ||
        rd_word(c, fighter + P::CLIMBING_THRU)) return declined;
    const auto position = coordinate(c, fighter + (side ? P::OBJ_ZPOSINT : P::OBJ_XPOSINT));
    if (!within(position, side ? R::RING_Z_CENTER : R::RING_X_CENTER, side ? 216 : (top ? 192 : 269)))
        return declined;
    if (side) return enter_side(c, fighter, mode);

    const auto edge = top ? R::MAT_TOP - 5 : R::MAT_BOT + 5;
    if (!can_interrupt(c, fighter) || rd_long(c, fighter + P::OBJ_ZPOS) != edge << 16 ||
        !(fighter_word(c, fighter, FighterWord::move_direction) & (top ? G::MOVE_DOWN : G::MOVE_UP)))
        return declined;
    if (!hold_direction(c, fighter) && !rd_word(c, fighter + P::BUT_VAL_CUR)) return declined;
    hit(enter);
    return {blocked, climb_with_script(c, fighter, script_for(c, fighter, top ? entrances.top : entrances.bottom), false)};
}

uint32_t side_exit_direction(gsp_t *c, uint32_t fighter)
{
    const auto x = coordinate(c, fighter + P::OBJ_XPOSINT);
    const auto edge = static_cast<int32_t>(sample_side(c, fighter,
        x > int(R::RING_X_CENTER) ? entrances.right_rope : entrances.left_rope).x);
    const bool right = edge > int(R::RING_X_CENTER);
    const auto contact = coordinate(c, fighter + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1));
    if (!(rd_word(c, fighter + P::STICK_VAL_CUR) & (right ? G::MOVE_RIGHT : G::MOVE_LEFT)) ||
        (right ? contact < edge : contact > edge)) return 0;
    return right ? G::MOVE_DOWN_RIGHT : G::MOVE_DOWN_LEFT;
}

bool leave_ring(gsp_t *c, uint32_t fighter, ExitRope rope)
{
    if (rope == ExitRope::top && (rd_word(c, fighter + P::STATUS_FLAGS) & (1u << P::B_ZOMBIE))) {
        hit(zombie);
        const auto script = script_for(c, fighter, exits.roll);
        return fighter_track(c, fighter, FighterTrack::main).read(TrackLong::script) == script || climb_with_script(c, fighter, script, false);
    }
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (mode == P::MODE_ATTACHED || mode == P::MODE_RUNNING || mode == P::MODE_OPPOVERHEAD) return true;
    const auto next_roster_row = slot_after_outside_opponent(c, fighter);
    const bool side = rope == ExitRope::side, top = rope == ExitRope::top;
    // The original side check reads relative to the next roster row, even when that row is empty.
    if (!next_roster_row || (side && rd_word(c, next_roster_row + P::CLIMBING_THRU) == 1)) return true;
    const auto position = coordinate(c, fighter + (side ? P::OBJ_ZPOSINT : P::OBJ_XPOSINT));
    if (!within(position, side ? R::RING_Z_CENTER : R::RING_X_CENTER, side ? 72 : (top ? 192 : 269)) ||
        !can_interrupt(c, fighter)) return true;
    const auto direction = side ? side_exit_direction(c, fighter) : 0;
    if (side ? !direction : rd_long(c, fighter + P::OBJ_ZPOS) != (top ? R::RING_TOP : R::RING_BOT) << 16)
        return true;
    if (hold_direction(c, fighter)) {
        if (side && mode == P::MODE_WAITANIM) return true;
    } else if (!rd_word(c, fighter + P::BUT_VAL_CUR)) {
        return true;
    }
    if (side && fighter_word(c, fighter, FighterWord::facing) != direction) {
        hit(turned);
        if (!turn_before_climbing(c, fighter, direction, FighterAnimationExit::leave_ring)) return false;
        wr_word(c, fighter + P::CLIMBING_THRU, 1);
        return true;
    }
    return start_exit(c, fighter, rope);
}

uint32_t slot_after_corner_occupant(gsp_t *c, bool right)
{
    auto row = A.process_ptrs;
    for (unsigned index = 0; index < G::NUM_WRES; ++index, row += 32) {
        const auto actor = wrestler_at_slot(c, row);
        if (!actor) continue;
        const auto mode = fighter_word(c, actor, FighterWord::mode);
        if (mode != P::MODE_ONTURNBKL && mode != P::MODE_CLIMBTURNBKL) continue;
        const auto x = coordinate(c, actor + P::OBJ_XPOSINT);
        if (right ? x > int(R::RING_X_CENTER) : x < int(R::RING_X_CENTER)) return row + 32;
    }
    return 0;
}

bool start_turnbuckle(gsp_t *c, uint32_t fighter)
{
    hit(p_climb);
    if (!start_climb_animation(c, fighter, script_for(c, fighter, A.climb_anims))) return false;
    set_living_mode(c, fighter, P::MODE_CLIMBTURNBKL);
    return true;
}

bool may_escape_turnbuckle(gsp_t *c, uint32_t fighter)
{
    if (fighter_word(c, fighter, FighterWord::character) == eq::sound_h::W_YOKO) return false;
    const auto closest = wrestler_at_slot(c, A.process_ptrs + 32 * fighter_target(c, fighter, TargetField::slot));
    const bool closest_dead = fighter_word(c, closest, FighterWord::mode) == P::MODE_DEAD;
    const auto side = fighter_word(c, fighter, FighterWord::team);
    for (unsigned index = 0; index < G::NUM_WRES; ++index) {
        const auto other = wrestler_at_slot(c, A.process_ptrs + 32 * index);
        if (other && other != fighter && fighter_word(c, other, FighterWord::team) != side &&
            (closest_dead || fighter_word(c, other, FighterWord::mode) != P::MODE_DEAD) &&
            fighter_word(c, other, FighterWord::ring_level)) return true;
    }
    return false;
}
}

RopeCrossingResult apply_rope_crossing(gsp_t *c, uint32_t fighter, ExitRope rope,
                                      RopeCrossing crossing, uint32_t blocked_directions)
{
    if (crossing == RopeCrossing::enter) return enter_ring(c, fighter, rope, blocked_directions);
    return {blocked_directions, leave_ring(c, fighter, rope)};
}

TurnbuckleAttempt apply_turnbuckle_climb(gsp_t *c, uint32_t fighter, uint32_t stick)
{
    TurnbuckleAttempt declined{false, true, stick, std::nullopt};
    if (!(stick & G::MOVE_UP) || fighter_word(c, fighter, FighterWord::ring_level) ||
        coordinate(c, fighter + P::OBJ_ZPOSINT) > int(R::RING_TOP + 5)) return declined;
    hit(p_corner);
    const bool right = coordinate(c, fighter + P::OBJ_XPOSINT) > int(R::RING_X_CENTER);
    const auto edge = static_cast<int32_t>(sample_side(c, fighter, right ? entrances.right_rope : entrances.left_rope).x);
    const auto contact = coordinate(c, fighter + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1));
    uint32_t face = right ? G::MOVE_UP_RIGHT : G::MOVE_UP_LEFT;
    if (right ? contact + 5 < edge : contact - 5 > edge) return declined;
    declined.approach = face;
    if (stick != face) return declined;
    if (const auto next_roster_row = slot_after_corner_occupant(c, right)) {
        declined.walk_input = next_roster_row;
        hit(p_taken);
        return declined;
    }
    hit(p_climbs);
    wr_word(c, fighter + P::OBJ_ZPOSINT, R::RING_TOP);
    if (rd_word(c, A.face_turnbuckle + 16 * fighter_word(c, fighter, FighterWord::character)))
        face ^= G::MOVE_UP | G::MOVE_DOWN | G::MOVE_LEFT | G::MOVE_RIGHT;
    set_fighter_word(c, fighter, FighterWord::next_facing, face);
    if (fighter_word(c, fighter, FighterWord::facing) == face) {
        const bool ok = start_turnbuckle(c, fighter);
        return {ok, ok, 0, std::nullopt};
    }
    hit(p_turn);
    const bool ok = turn_before_climbing(c, fighter, face, FighterAnimationExit::climb_turnbuckle);
    return {ok, ok, 0, std::nullopt};
}

bool publish_turnbuckle_attempt(gsp_t *c, const TurnbuckleAttempt &attempt)
{
    c->c = attempt.climbing;
    // Fast walking after a declined climb consumes the two values left by the corner check.
    if (attempt.ok && !attempt.climbing) {
        c->r[A4] = attempt.walk_input;
        if (attempt.approach) c->r[A3] = *attempt.approach;
    }
    return attempt.ok;
}

void apply_turnbuckle_bounds(gsp_t *c, uint32_t fighter)
{
    const auto animation = fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode);
    if (may_escape_turnbuckle(c, fighter)) {
        hit(escape);
        fighter_track(c, fighter, FighterTrack::main).write(TrackWord::mode, animation | eq::anim::MODE_NOCONFINE);
        return;
    }
    if (fighter_word(c, fighter, FighterWord::ring_level)) {
        set_fighter_word(c, fighter, FighterWord::ring_level, 0);
        set_fighter_word(c, fighter, FighterWord::ground_height, R::MAT_Y);
        if (coordinate(c, fighter + P::OBJ_ZPOSINT) < int(R::RING_TOP))
            wr_word(c, fighter + P::OBJ_ZPOSINT, R::RING_TOP);
        const auto x = coordinate(c, fighter + P::OBJ_XPOSINT);
        const bool right = x > int(R::RING_X_CENTER);
        const auto edge = sample_side(c, fighter, right ? entrances.right_rope : entrances.left_rope);
        if (edge.in_range && (right ? x > static_cast<int32_t>(edge.x) : x < static_cast<int32_t>(edge.x)))
            wr_word(c, fighter + P::OBJ_XPOSINT, edge.x);
    }
    fighter_track(c, fighter, FighterTrack::main).write(TrackWord::mode, animation & ~eq::anim::MODE_NOCONFINE);
}

bool apply_wait_animation(gsp_t *c, uint32_t fighter, FighterAnimationExit exit)
{
    switch (exit) {
    case FighterAnimationExit::enter_ring: return start_side_entrance(c, fighter);
    case FighterAnimationExit::climb_turnbuckle: return start_turnbuckle(c, fighter);
    case FighterAnimationExit::run_after_throw: return finish_flung_run_for(c, fighter);
    case FighterAnimationExit::leave_ring: return start_exit(c, fighter, ExitRope::side);
    }
    return false;
}

void bind_climb_exits(const Symbols &s)
{
    bind_process_ptrs(s);
    A.process_ptrs = s("process_ptrs");
    entrances = {s("climbin_top_anims"), s("climbin_bot_anims"), s("climbin_side_anims"), s("__blk209#jump_in"),
                 s("vln_left_matedge2"), s("vln_right_matedge2"), s("vln_left_rope"), s("vln_right_rope")};
    exits = {s("PCNT"), s("climbthru_top_anims"), s("climbthru_bot_anims"), s("climbthru_side_anims"),
             s("rollthru_top_anims"), s("__blk204#climb"), s("__blk373#dorun_flung")};
}

void bind_turnbuckle(const Symbols &s)
{
    A = {s("process_ptrs"), s("__blk185#face_turnbuckle"), s("__blk185#climb_anims"), s("__blk185#climb")};
}
} // namespace wwf::game
