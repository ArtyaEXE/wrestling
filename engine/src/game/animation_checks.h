#pragma once
#include "game/game.h"
#include <array>
#include <optional>

namespace wwf::game {

enum class AnimationCheck {
    stop_backward_slide,
    stop_backward_motion,
    halve_backward_speed,
    drift_from_ropes,
    drift_to_center,
    avoid_side_rope,
    drive_forward,
    super_kick_delay,
    fling_delay,
    hip_toss_delay,
    check_dead_mode,
    knock_out_drone,
    allow_pin,
    check_victory_pose,
    clear_held_buttons,
};

struct AnimationCheckBinding { const char *symbol; AnimationCheck check; };
inline constexpr std::array<AnimationCheckBinding, 15> animation_check_bindings = {{
    {"no_bk_xvel", AnimationCheck::stop_backward_slide},
    {"__blk231#no_bk_xvel", AnimationCheck::stop_backward_motion},
    {"halve_bk_xvel", AnimationCheck::halve_backward_speed},
    {"ckzpos", AnimationCheck::drift_from_ropes},
    {"set_xdrift", AnimationCheck::drift_to_center},
    {"check_xvel", AnimationCheck::avoid_side_rope},
    {"__blk1502#check_xvel", AnimationCheck::drive_forward},
    {"skick_delay", AnimationCheck::super_kick_delay},
    {"fling_delay", AnimationCheck::fling_delay},
    {"hiptoss_delay", AnimationCheck::hip_toss_delay},
    {"am_I_dead", AnimationCheck::check_dead_mode},
    {"__blk429#ko_if_drone", AnimationCheck::knock_out_drone},
    {"__blk429#set_pinable_bit", AnimationCheck::allow_pin},
    {"check_raisearm_bit", AnimationCheck::check_victory_pose},
    {"clear_opp_counts", AnimationCheck::clear_held_buttons},
}};

void bind_animation_checks(const Symbols &s);
std::optional<AnimationCheck> animation_check_at(uint32_t target);
void apply_animation_check(gsp_t *c, uint32_t fighter, AnimationCheck check);

bool try_player_animation_check(gsp_t *c, uint32_t fighter, AnimationCheck check);
bool invoke_reference_animation_check(gsp_t *c, AnimationCheck check);
bool register_reference_animation_checks(const Symbols &s);

} // namespace wwf::game
