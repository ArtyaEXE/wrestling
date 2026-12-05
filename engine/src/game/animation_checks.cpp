// Movement and match conditions selected by ANI_CODE.
#include "game/fighter_motion.h"
#include "game/animation_check_state.h"
#include "game/ladder_match.h"
#include "game/lifebar.h"
#include "xlat/eq.h"
#include <array>

namespace wwf::game {
namespace animation_check_state {
Match match;
native::Probe backward("animation: moving against facing"), slide("animation: sliding away from the ropes"),
    drift("animation: drifting towards the center"), redirected("animation: jump redirected"),
    recent("animation: move inside recovery window"), expired("animation: move past recovery window"),
    knockout("animation: drone can be knocked out"), dead("animation: no remaining health");
}

namespace {
namespace P = eq::plyr;
namespace N = eq::anim;
namespace G = eq::game;
using namespace animation_check_state;
using native::hit;
std::array<uint32_t, animation_check_bindings.size()> addresses;
native::Probe explicit_check("animation: applied condition using fighter state");

int16_t coordinate(gsp_t *c, uint32_t address)
{
    return static_cast<int16_t>(read_raw(c, address, 16));
}

bool faces_right(gsp_t *c, uint32_t fighter)
{
    return (read_raw(c, fighter + P::FACING_DIR, 16) & G::MOVE_RIGHT) != 0;
}

void set_animation_status(gsp_t *c, uint32_t fighter, bool active)
{
    const auto mode = read_raw(c, fighter + P::ANIMODE, 16);
    fighter_track(c, fighter, FighterTrack::main).write(TrackWord::mode, active ? mode | N::MODE_STATUS : mode & ~N::MODE_STATUS);
}

void correct_backward_motion(gsp_t *c, uint32_t fighter, AnimationCheck check)
{
    const auto speed = rd_long(c, fighter + P::OBJ_XVEL);
    const auto forward_speed = faces_right(c, fighter) ? speed : 0u - speed;
    if (static_cast<int32_t>(forward_speed) >= 0) return;
    hit(backward);
    if (check == AnimationCheck::halve_backward_speed) {
        wr_long(c, fighter + P::OBJ_XVEL, static_cast<int32_t>(speed) >> 1);
        return;
    }
    wr_long(c, fighter + P::OBJ_XVEL, 0);
    if (check == AnimationCheck::stop_backward_motion) wr_long(c, fighter + P::OBJ_ZVEL, 0);
}

void drift_from_ropes(gsp_t *c, uint32_t fighter)
{
    const auto z = coordinate(c, fighter + P::OBJ_ZPOSINT);
    const bool front = z > 0x510;
    if (!front && z > 0x442) return;
    hit(slide);
    wr_long(c, fighter + P::OBJ_ZVEL, front ? 0u - 0x24000 : 0x24000);
}

void drift_to_center(gsp_t *c, uint32_t fighter)
{
    if (read_raw(c, fighter + P::INRING, 16)) return;
    const auto delta = coordinate(c, fighter + P::OBJ_XPOSINT) - int(eq::display::RING_X_MID);
    if (delta > -0x60 && delta < 0x60) return;
    hit(drift);
    wr_long(c, fighter + P::OBJ_XVEL, delta > 0 ? 0u - 0x30000 : 0x30000);
}

void avoid_side_rope(gsp_t *c, uint32_t fighter)
{
    set_animation_status(c, fighter, false);
    const auto other = wrestler_at_slot(c, match.roster + 32 * fighter_target_slot_bits(c, fighter));
    if (read_raw(c, other + P::INRING, 16)) return;
    const bool right = coordinate(c, fighter + P::OBJ_XPOSINT) > int(eq::display::RING_X_MID);
    const auto speed = static_cast<int32_t>(rd_long(c, fighter + P::OBJ_XVEL));
    if ((speed < 0) == right) return;
    hit(redirected);
    wr_long(c, fighter + P::OBJ_XVEL, right ? 0u - 0x18000 : 0x18000);
    set_animation_status(c, fighter, true);
}

void drive_forward(gsp_t *c, uint32_t fighter)
{
    const bool right = faces_right(c, fighter);
    const auto speed = static_cast<int32_t>(rd_long(c, fighter + P::OBJ_XVEL));
    if (right ? speed > 0 : speed < 0) return;
    wr_long(c, fighter + P::OBJ_XVEL, right ? 0x20000 : 0u - 0x20000);
    wr_long(c, fighter + P::OBJ_ZVEL, 0);
}

void check_delay(gsp_t *c, uint32_t fighter, uint32_t timestamp, int32_t window)
{
    const auto slot = fighter + timestamp;
    const auto previous = rd_long(c, slot);
    const auto now = rd_long(c, match.tick);
    wr_long(c, slot, now);
    const bool delayed = static_cast<int32_t>(now - previous) < window;
    hit(delayed ? recent : expired);
    set_animation_status(c, fighter, delayed);
}

void check_dead_mode(gsp_t *c, uint32_t fighter)
{
    if (!player_health(c, read_raw(c, fighter + P::PLYRNUM, 16))) {
        hit(dead);
        set_animation_status(c, fighter, true);
        set_fighter_word(c, fighter, FighterWord::mode, P::MODE_DEAD);
        return;
    }
    set_animation_status(c, fighter, read_raw(c, fighter + P::PLYRMODE, 16) == P::MODE_DEAD);
}

void knock_out_drone(gsp_t *c, uint32_t fighter)
{
    const bool last_bout = read_raw(c, match.rumble, 16) || eight_on_one(read_ladder_position(c));
    if ((last_bout && read_raw(c, match.wrestlers, 16)) || read_raw(c, fighter + P::PLYR_TYPE, 16) != P::PTYPE_DRONE)
        return;
    const auto flags = read_raw(c, fighter + P::STATUS_FLAGS, 16);
    if (flags & ((1u << P::B_PINNED) | (1u << P::B_NO_KO))) return;
    hit(knockout);
    wr_word(c, fighter + P::STATUS_FLAGS, flags | P::M_KOD);
}

void clear_held_buttons(gsp_t *c, uint32_t fighter)
{
    const auto other = grapple_partner(c, fighter);
    for (const auto count : {P::PUNCHB_COUNT, P::BLOCKB_COUNT, P::SPUNCHB_COUNT, P::KICKB_COUNT, P::SKICKB_COUNT})
        wr_word(c, other + count, 0);
}
}

void bind_animation_checks(const Symbols &s)
{
    match = {s("PCNT"), s("royal_rumble"), s("wrestler_count"), s("process_ptrs")};
    bind_ladder_match(s);
    bind_life_data(s);
    for (size_t index = 0; index < addresses.size(); ++index)
        addresses[index] = s(animation_check_bindings[index].symbol);
}

std::optional<AnimationCheck> animation_check_at(uint32_t target)
{
    if (target) {
        for (size_t index = 0; index < addresses.size(); ++index)
            if (addresses[index] == target) return animation_check_bindings[index].check;
    }
    return std::nullopt;
}

void apply_animation_check(gsp_t *c, uint32_t fighter, AnimationCheck check)
{
    hit(explicit_check);
    switch (check) {
    case AnimationCheck::stop_backward_slide:
    case AnimationCheck::stop_backward_motion:
    case AnimationCheck::halve_backward_speed:
        correct_backward_motion(c, fighter, check);
        break;
    case AnimationCheck::drift_from_ropes:
        drift_from_ropes(c, fighter);
        break;
    case AnimationCheck::drift_to_center:
        drift_to_center(c, fighter);
        break;
    case AnimationCheck::avoid_side_rope:
        avoid_side_rope(c, fighter);
        break;
    case AnimationCheck::drive_forward:
        drive_forward(c, fighter);
        break;
    case AnimationCheck::super_kick_delay:
        if (read_raw(c, match.rumble, 16)) set_animation_status(c, fighter, false);
        else check_delay(c, fighter, P::LAST_SKICK, 120);
        break;
    case AnimationCheck::fling_delay:
        check_delay(c, fighter, P::LAST_FLING, 180);
        break;
    case AnimationCheck::hip_toss_delay:
        check_delay(c, fighter, P::LAST_HIPTOSS, 180);
        break;
    case AnimationCheck::check_dead_mode:
        check_dead_mode(c, fighter);
        break;
    case AnimationCheck::knock_out_drone:
        knock_out_drone(c, fighter);
        break;
    case AnimationCheck::allow_pin:
        wr_word(c, fighter + P::STATUS_FLAGS, read_raw(c, fighter + P::STATUS_FLAGS, 16) | P::M_PINABLE);
        break;
    case AnimationCheck::check_victory_pose:
        set_animation_status(c, fighter, !(rd_long(c, fighter + P::STATUS_FLAGS) & P::M_DID_RAISEARM));
        break;
    case AnimationCheck::clear_held_buttons:
        clear_held_buttons(c, fighter);
        break;
    }
}

} // namespace wwf::game
