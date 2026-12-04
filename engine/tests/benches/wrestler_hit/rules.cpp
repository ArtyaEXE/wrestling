#include "game/combat_rules.h"
#include "game/damage_rules.h"
#include <cstdio>

using namespace wwf;
using namespace game::combat;
namespace P = eq::plyr;
namespace G = eq::game;

// TAKER.ASM, standing Punch. Label targets are represented by the attack mode they start.
// REACT1.ASM gives Undertaker +35% offense and Shawn zero defense adjustment.
// LIFEBAR.ASM gives a drone in a two-drone match 110% damage.
bool first_hit(int x, int z, uint32_t expected_move, PunchAnimation expected_animation, uint32_t expected_life)
{
    const MoveRange standing{P::MODE_NORMAL, false, 75, 45, P::AMODE_HDBUTT, P::AMODE_PUNCH};
    const auto choice = choose_move(&standing, 1, P::AMODE_GRABTHROW, P::MODE_NORMAL, x, z);
    if (choice.target != expected_move || guard_stops(P::MODE_NORMAL, choice.target)) return false;

    const bool headbutt = choice.target == P::AMODE_HDBUTT;
    const auto reaction = face_hit_reaction(headbutt ? FaceStrike::headbutt : FaceStrike::punch, 0, 0, 0);
    const auto damage = scaled_strike(strike_damage(choice.target, false), kOffenseFactor, kDefenseFactor);
    const auto first = amplified_damage(-damage, 2);
    const auto change = change_health(163, match_damage(first, match_damage_factor(MatchDamageGroup::two_drones, true)),
                                      1u << 16, true);
    return reaction.animation == expected_animation && change.life == expected_life && !change.spared;
}

int main()
{
    if (!first_hit(75, 45, P::AMODE_HDBUTT, PunchAnimation::head_hit2, 136) ||
        !first_hit(76, 45, P::AMODE_PUNCH, PunchAnimation::head_hit, 146) ||
        !first_hit(75, 46, P::AMODE_PUNCH, PunchAnimation::head_hit, 146)) {
        std::fputs("Undertaker Punch distance, reaction or HP differs\n", stderr);
        return 1;
    }
    std::puts("Undertaker Punch: headbutt at both distance limits, punch beyond either limit; reaction and HP matched");
}
