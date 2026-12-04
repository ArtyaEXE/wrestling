#pragma once

#include <algorithm>
#include <cstdint>
#include "xlat/eq.h"

namespace wwf::game::combat {
// A move table is ordered. The first matching opponent mode wins, including on a tie in range.
struct MoveRange {
    uint32_t mode;
    bool single;
    uint32_t dx, dz, near_move, far_move;
};

enum class RangeMatch { no_mode, single, near, beyond_x, beyond_z };
struct MoveChoice {
    uint32_t target;
    RangeMatch match;
    const MoveRange *rule;
};

inline MoveChoice choose_move(const MoveRange *rules, unsigned count, uint32_t fallback,
                              uint32_t mode, int32_t distance_x, int32_t distance_z)
{
    for (unsigned i = 0; i < count; ++i) {
        const auto &rule = rules[i];
        if (mode != rule.mode) continue;
        if (rule.single) return {rule.near_move, RangeMatch::single, &rule};
        if (distance_x > static_cast<int32_t>(rule.dx)) return {rule.far_move, RangeMatch::beyond_x, &rule};
        if (distance_z > static_cast<int32_t>(rule.dz)) return {rule.far_move, RangeMatch::beyond_z, &rule};
        return {rule.near_move, RangeMatch::near, &rule};
    }
    return {fallback, RangeMatch::no_mode, nullptr};
}

enum class FaceStrike { punch, headbutt };
enum class PunchAnimation { head_hit, head_hit2, lose_balance, fall_back };
struct PunchReaction {
    uint32_t streak;
    PunchAnimation animation;
};

inline PunchReaction face_hit_reaction(FaceStrike strike, int32_t height, uint32_t previous_streak, uint32_t combo_count)
{
    if (strike == FaceStrike::headbutt) return {previous_streak, PunchAnimation::head_hit2};
    if (height >= 20) return {previous_streak, PunchAnimation::fall_back};
    const auto next = previous_streak + 1;
    if (next == 6) return {0, combo_count ? PunchAnimation::head_hit : PunchAnimation::lose_balance};
    return {next, PunchAnimation::head_hit};
}

inline bool guard_stops(uint32_t stance, uint32_t attack)
{
    return stance == eq::plyr::MODE_BLOCK && attack != eq::plyr::AMODE_BSTOMP && attack != eq::plyr::AMODE_BLBOWDROP;
}

// Both combat scales retain the low 32 product bits before the arithmetic shift.
inline int32_t scaled_strike(uint32_t base_damage, uint32_t offense_factor, uint32_t defense_factor)
{
    return static_cast<int32_t>(base_damage * offense_factor * defense_factor) >> 16;
}

// The first-hit bonus uses multiplier 2, giving 1.5 times the signed damage.
inline int32_t amplified_damage(int32_t delta, uint32_t multiplier)
{
    return static_cast<int32_t>(static_cast<uint32_t>(delta) * (multiplier + 1)) >> 1;
}

inline int32_t match_damage(uint32_t delta, uint32_t modifier)
{
    return static_cast<int32_t>(delta * modifier) >> 8;
}

struct HealthChange {
    int32_t delta;
    uint32_t life;
    bool spared;
};

inline HealthChange change_health(uint32_t previous, int32_t damage_or_healing, uint32_t speed, bool match_active)
{
    const int32_t delta = static_cast<int32_t>(static_cast<uint32_t>(damage_or_healing) * speed) >> 16;
    const auto total = static_cast<int32_t>(previous + static_cast<uint32_t>(delta));
    if (total > 0) return {delta, std::min<uint32_t>(total, eq::lifebar_asm::LIFE_MAX), false};
    if (total > -10 && delta <= -20) return {delta, 5, true};
    return {delta, match_active ? 0u : eq::lifebar_asm::LIFE_MAX, false};
}
}
