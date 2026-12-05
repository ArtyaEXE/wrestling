// Walking, turning and rope rebounds use the fighter's movement and animation state.
#include "game/fighter_motion.h"
#include "game/walk_state.h"
#include "game/mat_sounds.h"
#include "game/ropes.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace walk_state {
Tables A;
native::Probe p_walk("walk (C++): execute_walk"), p_sound("walk (C++): step sound"), p_turn("walk (C++): turning"),
    p_turn_rest("walk (C++): turning, stick at rest: stop"), p_stand("walk (C++): stick at rest: stand"),
    p_step("walk (C++): a walk handler"), p_blocked("walk (C++): down blocked: sideways"),
    p_sv_back("walk (C++): set_velocities: backing up"), p_sv_gnd("walk (C++): set_velocities: opponent down / walking fast"),
    p_sv_back_z("walk (C++): set_velocities: backing up or down"), p_risk("walk (C++): change_walk_anim: risk cleared"),
    p_fast("walk (C++): change_walk_anim: fast legs"), p_unint("walk (C++): change_walk_anim: torso uninterruptible"),
    p_bounce("walk (C++): bounce_off_ropes: bounce"), p_bounce_risk("walk (C++): bounce_off_ropes: high risk armed"),
    p_bounce_left("walk (C++): bounce_off_ropes: running left");
}
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace N = eq::anim;
namespace D = eq::display;
using namespace walk_state;
using native::hit;

constexpr auto horizontal = G::MOVE_LEFT | G::MOVE_RIGHT;
constexpr auto vertical = G::MOVE_UP | G::MOVE_DOWN;
constexpr uint32_t slower = 256 * 90 / 100, boosted = 256 * 150 / 100;

bool walks(uint32_t direction)
{
    switch (direction) {
    case G::MOVE_UP: case G::MOVE_DOWN:
    case G::MOVE_LEFT: case G::MOVE_UP_LEFT: case G::MOVE_DOWN_LEFT:
    case G::MOVE_RIGHT: case G::MOVE_UP_RIGHT: case G::MOVE_DOWN_RIGHT:
        return true;
    default:
        return false;
    }
}

uint32_t direction_index(uint32_t direction)
{
    switch (direction) {
    case G::MOVE_UP_RIGHT: return 1;
    case G::MOVE_RIGHT: return 2;
    case G::MOVE_DOWN_RIGHT: return 3;
    case G::MOVE_DOWN: return 4;
    case G::MOVE_DOWN_LEFT: return 5;
    case G::MOVE_LEFT: return 6;
    case G::MOVE_UP_LEFT: return 7;
    default: return 0;
    }
}

uint32_t fighter_table(gsp_t *c, uint32_t fighter, uint32_t table)
{
    return rd_long(c, table + 32 * fighter_word(c, fighter, FighterWord::character));
}

uint32_t paired_animation(gsp_t *c, uint32_t fighter, uint32_t table, uint32_t next_facing)
{
    const auto from = direction_index(fighter_word(c, fighter, FighterWord::facing)) / 2;
    const auto to = direction_index(next_facing) / 2;
    return rd_long(c, fighter_table(c, fighter, table) + 32 * (4 * from + to));
}

uint32_t opponent_pose(gsp_t *c, uint32_t fighter)
{
    const auto closest = wrestler_process_at(c, fighter_target(c, fighter, TargetField::slot));
    return fighter_word(c, closest, FighterWord::mode);
}

uint32_t scale_velocity(uint32_t value, uint32_t factor)
{
    return static_cast<int32_t>(value * factor) >> 8;
}

void stop_walking(gsp_t *c, uint32_t fighter)
{
    wr_long(c, fighter + P::OBJ_XVEL, 0);
    wr_long(c, fighter + P::OBJ_ZVEL, 0);
}

bool animate_walk(gsp_t *c, uint32_t fighter, WalkDirections &directions)
{
    wr_word(c, fighter + P::CONSECUTIVE_HITS, 0);
    if (!(rd_word(c, fighter + P::RISK) & 0x8000u)) {
        hit(p_risk);
        wr_word(c, fighter + P::RISK, 0);
    }
    const bool fast = rd_word(c, fighter + P::WALK_FAST) || opponent_pose(c, fighter) == P::MODE_ONGROUND;
    if (fast) hit(p_fast);
    set_fighter_animation_speed(c, fighter, fast ? 0xcd : 0x100);

    // Includes the move call, the step handler, its animation update and the track call.
    constexpr unsigned track_caller_slots = 4;
    if (fighter_track(c, fighter, FighterTrack::secondary).read(TrackWord::mode) & N::MODE_UNINT) {
        hit(p_unint);
    } else {
        const auto torso = paired_animation(c, fighter, A.torso_anims, fighter_word(c, fighter, FighterWord::next_facing));
        if (!animate_walk_track(c, fighter, torso, WalkTrack::torso, directions, track_caller_slots)) return false;
    }
    const auto from = direction_index(fighter_word(c, fighter, FighterWord::move_direction));
    const auto to = direction_index(fighter_word(c, fighter, FighterWord::facing));
    const auto legs = rd_long(c, fighter_table(c, fighter, A.leg_anims) + 32 * (8 * from + to));
    return animate_walk_track(c, fighter, legs, WalkTrack::main, directions, track_caller_slots);
}
}

uint32_t rotate_fighter_toward(gsp_t *c, uint32_t fighter, uint32_t direction)
{
    const auto script = paired_animation(c, fighter, A.rotate_anims, direction);
    set_fighter_word(c, fighter, FighterWord::next_facing, direction);
    set_fighter_word(c, fighter, FighterWord::facing, direction);
    return script;
}

void apply_walk_velocity(gsp_t *c, uint32_t fighter, WalkDirections &directions)
{
    const auto movement = fighter_word(c, fighter, FighterWord::move_direction);
    const auto row = fighter_table(c, fighter, A.velocity_tables) + 64 * direction_index(movement);
    auto x = rd_long(c, row);
    auto z = rd_long(c, row + 32);
    const auto pose = rd_word(c, fighter + P::WALK_FAST) ? P::MODE_ONGROUND : opponent_pose(c, fighter);
    if (pose == P::MODE_ONGROUND || pose == P::MODE_DEAD) {
        hit(p_sv_gnd);
        x = scale_velocity(x, boosted);
    } else {
        directions = {movement, fighter_word(c, fighter, FighterWord::facing)};
        if (((directions.movement | directions.facing) & horizontal) == horizontal) {
            hit(p_sv_back);
            x = scale_velocity(x, slower);
        }
    }
    if (((directions.movement | directions.facing) & vertical) == vertical) {
        hit(p_sv_back_z);
        z = scale_velocity(z, slower);
    }
    wr_long(c, fighter + P::OBJ_XVEL, x);
    wr_long(c, fighter + P::OBJ_ZVEL, z);
}

bool apply_walking(gsp_t *c, uint32_t fighter, WalkDirections &directions)
{
    hit(p_walk);
    if (fighter_word(c, fighter, FighterWord::move_direction) && !(rd_word(c, A.pcnt) & 31)) {
        hit(p_sound);
        if (!play_walk_step(c, directions)) return false;
    }
    auto movement = fighter_word(c, fighter, FighterWord::move_direction);
    if ((fighter_track(c, fighter, FighterTrack::main).read(TrackWord::mode) | fighter_track(c, fighter, FighterTrack::secondary).read(TrackWord::mode)) & N::MODE_INTURN) {
        hit(p_turn);
        if (!movement) {
            hit(p_turn_rest);
            stop_walking(c, fighter);
        }
        return true;
    }

    set_fighter_word(c, fighter, FighterWord::attack_type, 0);
    if (!walks(movement)) {
        hit(p_stand);
        set_fighter_word(c, fighter, FighterWord::move_direction, 0);
        stop_walking(c, fighter);
        const auto script = rotate_fighter_toward(c, fighter, fighter_word(c, fighter, FighterWord::next_facing));
        return animate_walk_track(c, fighter, script, WalkTrack::main, directions, 3);
    }

    hit(p_step);
    if (movement & horizontal) {
        const auto control = rd_word(c, fighter + P::OBJ_CONTROL);
        wr_word(c, fighter + P::OBJ_CONTROL, movement & G::MOVE_LEFT ? control | D::M_FLIPH : control & ~D::M_FLIPH);
        if ((movement & G::MOVE_DOWN) && (fighter_word(c, fighter, FighterWord::allowed_directions) & G::MOVE_DOWN)) {
            hit(p_blocked);
            movement &= horizontal;
        }
    }
    set_fighter_word(c, fighter, FighterWord::move_direction, movement);
    apply_walk_velocity(c, fighter, directions);
    return animate_walk(c, fighter, directions);
}

bool apply_rope_bounce(gsp_t *c, uint32_t fighter)
{
    if (fighter_word(c, fighter, FighterWord::ring_level)) return true;
    const auto index = fighter_word(c, fighter, FighterWord::character);
    const auto near = static_cast<int16_t>(read_raw(c, A.bounce_xoffsets + 16 * index, 16));
    const bool right = (fighter_word(c, fighter, FighterWord::move_direction) & G::MOVE_RIGHT) != 0;
    if (!right) hit(p_bounce_left);
    const auto line = right ? A.vln_right_rope : A.vln_left_rope;
    const auto rope = static_cast<int32_t>(sample_ring_line(c, line, rd_word(c, fighter + P::OBJ_ZPOSINT)).x);
    const auto contact = static_cast<int16_t>(read_raw(c, fighter + (right ? P::OBJ_COLLX2 : P::OBJ_COLLX1), 16));
    if (right ? contact <= rope + near : contact > rope - near) return true;

    hit(p_bounce);
    if (!fighter_word(c, fighter, FighterWord::getup_time) && !rd_word(c, fighter + P::RISK)) {
        hit(p_bounce_risk);
        wr_word(c, fighter + P::RISK, 60);
    }
    const auto script = rd_long(c, A.bounce_anims + 32 * index);
    if (!start_fighter_animation(c, fighter, script, AnimationStart::restart, nullptr, 2)) return false;
    if (fighter_word(c, fighter, FighterWord::mode) != P::MODE_DEAD)
        set_fighter_word(c, fighter, FighterWord::mode, P::MODE_BOUNCING);
    return true;
}

void bind_walk(const Symbols &s)
{
    bind_mat_sounds(s);
    bind_process_ptrs(s);
    A = {s("PCNT"), s("__blk573#wres_torso_anims"),
         s("__blk573#wres_leg_anims"), s("__blk581#wres_rotate_anims"), s("__blk594#wres_velocity_tables"),
         s("__blk586#bounce_xoffsets"), s("__blk586#bounce_anims"), s("vln_left_rope"), s("vln_right_rope")};
    bind_reference_walk(s);
}

} // namespace wwf::game
