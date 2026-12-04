#pragma once

#include <cstdint>
#include "xlat/eq.h"

namespace wwf::game::combat {

struct StrikeDamage {
    uint32_t mode;
    uint16_t initial, repeated;
};

// The attack modes index REACT1's damage rows. The second value applies after a recent hit.
inline constexpr StrikeDamage kStrikeDamage[] = {
    {eq::plyr::AMODE_PUNCH, eq::damage::D_PUNCH, eq::damage::RD_PUNCH},
    {eq::plyr::AMODE_HDBUTT, eq::damage::D_HDBUTT, eq::damage::RD_HDBUTT},
    {eq::plyr::AMODE_KICK, eq::damage::D_KICK, eq::damage::RD_KICK},
    {eq::plyr::AMODE_FLYKICK, eq::damage::D_FLYKICK, eq::damage::RD_FLYKICK},
    {eq::plyr::AMODE_GRABTHROW, eq::damage::D_GRABTHROW, eq::damage::RD_GRABTHROW},
    {eq::plyr::AMODE_UPRCUT, eq::damage::D_UPRCUT, eq::damage::RD_UPRCUT},
    {eq::plyr::AMODE_LBOWDROP, eq::damage::D_LBDROP, eq::damage::RD_LBDROP},
    {eq::plyr::AMODE_GRABHOLD, eq::damage::D_GRBHOLD, eq::damage::RD_GRBHOLD},
    {eq::plyr::AMODE_GRABFLING, eq::damage::D_GRBFLNG, eq::damage::RD_GRBFLNG},
    {eq::plyr::AMODE_PUSH, eq::damage::D_PUSH, eq::damage::RD_PUSH},
    {eq::plyr::AMODE_URN, eq::damage::D_BCKHAND, eq::damage::RD_BCKHAND},
    {eq::plyr::AMODE_BIGBOOT, eq::damage::D_BIGBOOT, eq::damage::RD_BIGBOOT},
    {eq::plyr::AMODE_KNEE, eq::damage::D_KNEE, eq::damage::RD_KNEE},
    {eq::plyr::AMODE_HDBUTT2, eq::damage::D_HDKNEES, eq::damage::RD_HDKNEES},
    {eq::plyr::AMODE_BOXPUNCH, eq::damage::D_BOXPUNCH, eq::damage::RD_BOXPUNCH},
    {eq::plyr::AMODE_STOMP, eq::damage::D_STOMP, eq::damage::RD_STOMP},
    {eq::plyr::AMODE_SPINKICK, eq::damage::D_SPINKIK, eq::damage::RD_SPINKIK},
    {eq::plyr::AMODE_CLINE, eq::damage::D_CLINE, eq::damage::RD_CLINE},
    {eq::plyr::AMODE_HEADHOLD, eq::damage::D_HEDHOLD, eq::damage::RD_HEDHOLD},
    {eq::plyr::AMODE_JUMPKICK, eq::damage::D_JUMPKICK, eq::damage::RD_JUMPKICK},
    {eq::plyr::AMODE_RUN, eq::damage::D_RUN, eq::damage::RD_RUN},
    {eq::plyr::AMODE_PUPPET, eq::damage::D_PUPPET, eq::damage::RD_PUPPET},
    {eq::plyr::AMODE_BACKHAND, eq::damage::D_BCKHAND, eq::damage::RD_BCKHAND},
    {eq::plyr::AMODE_BUZZ, eq::damage::D_BUZZ, eq::damage::RD_BUZZ},
    {eq::plyr::AMODE_HAYMAKER, eq::damage::D_HAYMAKER, eq::damage::RD_HAYMAKER},
    {eq::plyr::AMODE_BLBOWDROP, eq::damage::D_BLBDROP, eq::damage::RD_BLBDROP},
    {eq::plyr::AMODE_BSTOMP, eq::damage::D_BSTOMP, eq::damage::RD_BSTOMP},
    {eq::plyr::AMODE_HEADKNEES, eq::damage::D_HDKNEES, eq::damage::RD_HDKNEES},
    {eq::plyr::AMODE_EARSLAP, eq::damage::D_EARSLAP2, eq::damage::RD_EARSLAP2},
    {eq::plyr::AMODE_HAMMER, eq::damage::D_HAMMER2, eq::damage::RD_HAMMER2},
    {eq::plyr::AMODE_BUTTSTOMP, eq::damage::D_BUTTSTOMP, eq::damage::RD_BUTTSTOMP},
    {eq::plyr::AMODE_PUPPET2, eq::damage::D_ATT31, eq::damage::RD_ATT31},
    {eq::plyr::AMODE_PUPPET_HDGRAB, eq::damage::D_ATT32, eq::damage::RD_ATT32},
    {eq::plyr::AMODE_TOMB, eq::damage::D_TOMB, eq::damage::RD_TOMB},
    {eq::plyr::AMODE_BIGKNEE, eq::damage::D_BIGKNEE, eq::damage::RD_BIGKNEE},
    {eq::plyr::AMODE_SHNBFKIK, eq::damage::D_FLPKIK, eq::damage::RD_FLPKIK},
    {eq::plyr::AMODE_SHNSPDKIK, eq::damage::D_SPDKIK, eq::damage::RD_SPDKIK},
    {eq::plyr::AMODE_SHNSPDKIK2, eq::damage::D_SPDKIK2, eq::damage::RD_SPDKIK2},
    {eq::plyr::AMODE_HITCHECK, eq::damage::D_HITCK, eq::damage::RD_HITCK},
    {eq::plyr::AMODE_UPRCUT2, eq::damage::D_ARMBRK, eq::damage::RD_ARMBRK},
    {eq::plyr::AMODE_RSLASH, eq::damage::D_RSLASH, eq::damage::RD_RSLASH},
    {eq::plyr::AMODE_HEADDSLASH, eq::damage::D_HEADDSLASH, eq::damage::RD_HEADDSLASH},
    {eq::plyr::AMODE_HEADUSLASH, eq::damage::D_HEADUSLASH, eq::damage::RD_HEADUSLASH},
    {eq::plyr::AMODE_RSLASH2, eq::damage::D_RSLASH2, eq::damage::RD_RSLASH2},
    {eq::plyr::AMODE_HDBUTT_STAY, eq::damage::D_HDBUTT_STAY, eq::damage::RD_HDBUTT_STAY},
    {eq::plyr::AMODE_FIRE_PUNCH, eq::damage::D_FIRE_PUNCH, eq::damage::RD_FIRE_PUNCH},
    {eq::plyr::AMODE_BSTOMP2, eq::damage::D_BSTOMP2, eq::damage::RD_BSTOMP2},
    {eq::plyr::AMODE_GUTPUSH, eq::damage::D_GUTPUSH, eq::damage::RD_GUTPUSH},
    {eq::plyr::AMODE_SUPER_KICK, eq::damage::D_SPINKIK, eq::damage::RD_SPINKIK},
    {eq::plyr::AMODE_PUNCH2, eq::damage::D_PUNCH2, eq::damage::RD_PUNCH2},
    {eq::plyr::AMODE_HDBUTT3, eq::damage::D_BCKHAND, eq::damage::RD_BCKHAND},
    {eq::plyr::AMODE_LBOWDROP2, eq::damage::D_LBDROP2, eq::damage::RD_LBDROP2},
    {eq::plyr::AMODE_STOMP2, eq::damage::D_STOMP2, eq::damage::RD_STOMP2},
    {eq::plyr::AMODE_PUPPET_NOFLAIL, 0, 0},
    {eq::plyr::AMODE_PUPPET_TOSS, 0, 0},
    {eq::plyr::AMODE_NAPALM, eq::damage::D_NAPALM, eq::damage::RD_NAPALM},
};

constexpr bool strike_damage_in_order()
{
    uint32_t mode = 0;
    for (const auto &row : kStrikeDamage)
        if (row.mode != mode++) return false;
    return mode == eq::plyr::AMODE_NAPALM + 1;
}
static_assert(strike_damage_in_order(), "damage rows must follow the attack mode numbers");

constexpr uint16_t strike_damage(uint32_t mode, bool recent)
{
    const auto &damage = kStrikeDamage[mode];
    return recent ? damage.repeated : damage.initial;
}

// REACT1 uses the same offense and defense factors for every fighter, including the spare slot.
inline constexpr uint32_t kOffenseFactor = 256 + eq::game::_35PCT;
inline constexpr uint32_t kDefenseFactor = 256;

enum class MatchDamageGroup : unsigned { no_drones, one_drone, two_drones, three_drones, eight_on_one, buddy, rumble };

struct MatchDamageScale {
    uint16_t drone, player;
};

// LIFEBAR also indexes these rows by the number of consecutive occupied drone slots.
inline constexpr MatchDamageScale kMatchDamageScale[] = {
    {eq::game::_85PCT, eq::game::_85PCT},
    {eq::game::_100PCT, eq::game::_100PCT},
    {eq::game::_110PCT, eq::game::_90PCT},
    {eq::game::_125PCT, eq::game::_75PCT},
    {eq::game::_145PCT, eq::game::_60PCT},
    {eq::game::_110PCT, eq::game::_90PCT},
    {eq::game::_130PCT, eq::game::_30PCT},
};

constexpr uint16_t match_damage_factor(MatchDamageGroup group, bool drone)
{
    const auto &scale = kMatchDamageScale[static_cast<unsigned>(group)];
    return drone ? scale.drone : scale.player;
}

}  // namespace wwf::game::combat
