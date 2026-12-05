#pragma once

#include "xlat/eq.h"
#include <array>
#include <cstdint>
#include <initializer_list>

namespace wwf::game::sound_data {
constexpr unsigned kMoveSlots = eq::sound_h::LAST_MOVE + 1;
constexpr unsigned kWrestlerRows = eq::sound_h::W_LUGER + 1;
constexpr uint16_t kUseDefault = eq::sound_h::W_LOOKUP;
constexpr uint32_t kRandomFlag = 0x1000;

using MoveSounds = std::array<uint16_t, kMoveSlots>;

// DCSSOUND's move slots are the two attack sounds followed by the two impact sounds.
// The final moves use fewer slots. A zero in the defaults means silence.

constexpr MoveSounds kDefaults = {
    0x0012, 0x0032, 0x1001, 0x002d,                // punch
    0x0017, 0, 0x001b, 0x002e,                     // head butt
    0x0011, 0x0032, 0x0018, 0x007c,                // kick
    0x0011, 0x0079, 0x001b, 0x0071,                // flying kick
    0, 0x0028, 0, 0x001a,                          // grab throw
    0x0016, 0x002c, 0x0001, 0x0072,                // uppercut
    0x0011, 0x0032, 0x0005, 0x0073,                // elbow drop
    0, 0x0028, 0, 0,                               // grab hold
    0, 0x0028, 0, 0x001a,                          // grab fling
    0, 0x0079, 0x0007, 0x0026,                     // push
    0, 0x0028, 0, 0x001a,                          // hip toss
    0x0017, 0x007a, 0x0074, 0,                     // big boot
    0x0012, 0x0032, 0x001b, 0x002d,                // super punch
    0, 0x0079,                                     // turnbuckle dive
    0x1002, 0x1003,                                // rug slam
    0x00a9, 0x0072,                                // razor slash
    0x0059,                                        // throw yell
};

constexpr MoveSounds kBret = {
    kUseDefault, 0x1022, kUseDefault, 0x1030,      // punch
    kUseDefault, 0x1023, kUseDefault, 0x1031,      // head butt
    kUseDefault, 0x1024, kUseDefault, 0x1032,      // kick
    kUseDefault, 0x1025, kUseDefault, 0x1033,      // flying kick
    kUseDefault, 0x1027, kUseDefault, 0x1035,      // grab throw
    kUseDefault, 0x1026, kUseDefault, 0x1034,      // uppercut
    kUseDefault, 0x1029, kUseDefault, 0x1037,      // elbow drop
    kUseDefault, 0x1028, kUseDefault, 0x1036,      // grab hold
    kUseDefault, 0x1027, kUseDefault, 0x1035,      // grab fling
    kUseDefault, 0x102b, kUseDefault, 0x1039,      // push
    kUseDefault, 0x102c, kUseDefault, 0x103a,      // hip toss
    kUseDefault, 0x102a, kUseDefault, 0x1038,      // big boot
    kUseDefault, 0x102e, kUseDefault, 0x103c,      // super punch
    kUseDefault, kUseDefault,                      // turnbuckle dive
    kUseDefault, 0x103d,                           // rug slam
    kUseDefault, kUseDefault,                      // razor slash
    kUseDefault,                                   // throw yell
};

constexpr MoveSounds kRazor = {
    kUseDefault, 0x0031, kUseDefault, 0x103f,      // punch
    kUseDefault, 0x0274, kUseDefault, 0x0269,      // head butt
    kUseDefault, 0x1040, kUseDefault, 0x103f,      // kick
    kUseDefault, 0x1041, kUseDefault, 0x103e,      // flying kick
    kUseDefault, 0x1041, kUseDefault, 0x026e,      // grab throw
    kUseDefault, 0x1040, kUseDefault, 0x103e,      // uppercut
    kUseDefault, 0x0278, kUseDefault, 0x103e,      // elbow drop
    kUseDefault, 0x0279, kUseDefault, 0x026e,      // grab hold
    kUseDefault, 0x1041, kUseDefault, 0x026d,      // grab fling
    kUseDefault, 0x1040, kUseDefault, 0x026f,      // push
    kUseDefault, 0x1041, kUseDefault, 0x0270,      // hip toss
    kUseDefault, 0x0271, kUseDefault, 0x0077,      // big boot
    kUseDefault, 0x1041, kUseDefault, 0x103e,      // super punch
    kUseDefault, 0x1041,                           // turnbuckle dive
    kUseDefault, kUseDefault,                      // rug slam
    kUseDefault, 0x026f,                           // razor slash
    kUseDefault,                                   // throw yell
};

constexpr MoveSounds kDoink = {
    kUseDefault, 0x1006, kUseDefault, 0x1013,      // punch
    kUseDefault, 0x1007, 0x1000, 0x1014,           // head butt
    kUseDefault, 0x1008, kUseDefault, 0x1015,      // kick
    kUseDefault, 0x1009, kUseDefault, 0x1016,      // flying kick
    kUseDefault, 0x1020, kUseDefault, 0x1021,      // grab throw
    kUseDefault, 0x1011, kUseDefault, 0x101e,      // uppercut
    kUseDefault, 0x100c, kUseDefault, 0x1019,      // elbow drop
    kUseDefault, 0x100b, kUseDefault, 0x1018,      // grab hold
    kUseDefault, 0x1020, kUseDefault, 0x1021,      // grab fling
    kUseDefault, 0x100e, kUseDefault, 0x101b,      // push
    kUseDefault, 0x100f, kUseDefault, 0x101c,      // hip toss
    kUseDefault, 0x0202, kUseDefault, 0x020c,      // big boot
    kUseDefault, 0x1011, kUseDefault, 0x101e,      // super punch
    kUseDefault, kUseDefault,                      // turnbuckle dive
    kUseDefault, 0x101f,                           // rug slam
    kUseDefault, kUseDefault,                      // razor slash
    kUseDefault,                                   // throw yell
};

constexpr MoveSounds kAllDefaults = [] {
    MoveSounds sounds{};
    for (auto &sound : sounds) sound = kUseDefault;
    return sounds;
}();
constexpr MoveSounds kBamBam = [] {
    auto sounds = kAllDefaults;
    sounds[eq::sound_h::SPUNCH_T1] = 0x1042;
    return sounds;
}();
constexpr std::array<MoveSounds, kWrestlerRows> kWrestlerSounds = {
    kBret, kRazor, kBret, kAllDefaults, kBret, kBamBam, kDoink, kAllDefaults, kBret,
};

constexpr uint16_t move_sound(unsigned wrestler, unsigned slot)
{
    return wrestler < kWrestlerRows && slot < kMoveSlots ? kWrestlerSounds[wrestler][slot] : 0;
}

constexpr uint16_t default_sound(unsigned slot)
{
    return slot < kMoveSlots ? kDefaults[slot] : 0;
}

struct Variants {
    unsigned count;
    std::array<uint16_t, 6> ids;
};

constexpr Variants variants(std::initializer_list<uint16_t> ids)
{
    Variants list{static_cast<unsigned>(ids.size()), {}};
    unsigned slot = 0;
    for (const auto id : ids) list.ids[slot++] = id;
    return list;
}

// Keep the original order and repeated choices. RNDRNG0 draws over every slot, including repeats.
constexpr std::array kRandomVariants = {
    variants({0x001b, 0x001b, 0x001b, 0x00b2}),                 // 00 doink_hdbutt_l
    variants({0x0001, 0x0002, 0x0019, 0x001b}),                 // 01 generic_punch_l
    variants({0x0072, 0x0071, 0x007c, 0x0074, 0x00ae, 0x00af}), // 02 generic_rugslam_l
    variants({0x00c1, 0x00c3}),                                 // 03 generic_rslam_impact_l
    variants({0x0072, 0x0071, 0x007c, 0x0074, 0x00ae, 0x00af}), // 04 doink_rugslam_l
    variants({0x00c1, 0x00c1, 0x00c3, 0x00c3, 0x00ac, 0x00ad}), // 05 doink_rugslam_impact_l
    variants({0x0235, 0x021b}),                                 // 06 doink_face_a
    variants({0x0234, 0x021c}),                                 // 07 doink_head_a
    variants({0x0224, 0x0225, 0x0226}),                         // 08 doink_kick_a
    variants({0x021d, 0x021e, 0x021f}),                         // 09 doink_drop_a
    variants({0x0224, 0x0225, 0x0226}),                         // 0a doink_kick_a
    variants({0x0220, 0x0221}),                                 // 0b doink_reach_a
    variants({0x021d, 0x021e, 0x021f}),                         // 0c doink_drop_a
    variants({0x021b, 0x0224, 0x0225, 0x0226}),                 // 0d doink_stomp_a
    variants({0x0227, 0x0228}),                                 // 0e doink_push_a
    variants({0x021d, 0x021e, 0x021f, 0x0207, 0x0208, 0x0209}), // 0f doink_hip_a
    variants({0x0229, 0x022a}),                                 // 10 doink_jump_a
    variants({0x0206, 0x021b}),                                 // 11 doink_super_a
    variants({0x0224, 0x0225, 0x0226}),                         // 12 doink_kick_a
    variants({0x0200, 0x0201, 0x0202}),                         // 13 doink_face_v
    variants({0x0200, 0x022b}),                                 // 14 doink_head_v
    variants({0x0205, 0x022c}),                                 // 15 doink_kick_v
    variants({0x022b, 0x0200, 0x0202, 0x0202, 0x0202, 0x0202}), // 16 doink_drop_v
    variants({0x022c, 0x0203, 0x022d}),                         // 17 doink_elbow_v
    variants({0x022e, 0x022f}),                                 // 18 doink_lift_v
    variants({0x022c, 0x0203, 0x022d}),                         // 19 doink_elbow_v
    variants({0x022c, 0x022d, 0x0204}),                         // 1a doink_stomp_v
    variants({0x0230, 0x0231}),                                 // 1b doink_push_v
    variants({0x0232, 0x0233}),                                 // 1c doink_hip_v
    variants({0x022b, 0x0204, 0x022c}),                         // 1d doink_jump_v
    variants({0x020a, 0x020c}),                                 // 1e doink_super_v
    variants({0x0203, 0x0204, 0x022c}),                         // 1f doink_slam_v
    variants({0x0222, 0x0223}),                                 // 20 doink_lift_a
    variants({0x022e, 0x022f}),                                 // 21 doink_lift_v
    variants({0x023e, 0x0240, 0x0242}),                         // 22 hart_face_a
    variants({0x023d, 0x0240, 0x024a}),                         // 23 hart_head_a
    variants({0x0242, 0x024d}),                                 // 24 hart_kick_a
    variants({0x0247, 0x0248, 0x0249}),                         // 25 hart_drop_a
    variants({0x0241, 0x024d}),                                 // 26 hart_knee_a
    variants({0x023f, 0x024b, 0x024c}),                         // 27 hart_reach_a
    variants({0x0243, 0x0244}),                                 // 28 hart_lift_a
    variants({0x0247, 0x0248, 0x0249}),                         // 29 hart_elbow_a
    variants({0x023d, 0x0240}),                                 // 2a hart_stomp_a
    variants({0x024f, 0x024a}),                                 // 2b hart_push_a
    variants({0x0242, 0x0244, 0x0247, 0x0248, 0x0249}),         // 2c hart_hip_a
    variants({0x0245, 0x024e}),                                 // 2d hart_jump_a
    variants({0x0242, 0x024d}),                                 // 2e hart_super_a
    variants({0x0240, 0x024f, 0x0240}),                         // 2f hart_slam_a
    variants({0x0251, 0x0252, 0x0253}),                         // 30 hart_face_v
    variants({0x025c, 0x0253, 0x0262}),                         // 31 hart_head_v
    variants({0x0250, 0x0254, 0x0255}),                         // 32 hart_kick_v
    variants({0x0251, 0x0252, 0x0253, 0x025c}),                 // 33 hart_drop_v
    variants({0x0250, 0x0254, 0x0255}),                         // 34 hart_kick_v
    variants({0x0258, 0x0259}),                                 // 35 hart_reach_v
    variants({0x025a, 0x025b}),                                 // 36 hart_lift_v
    variants({0x0256, 0x0257}),                                 // 37 hart_elbow_v
    variants({0x0256, 0x0257}),                                 // 38 hart_elbow_v
    variants({0x025d, 0x025e}),                                 // 39 hart_push_v
    variants({0x025f, 0x0260}),                                 // 3a hart_hip_v
    variants({0x0264, 0x0256, 0x0261}),                         // 3b hart_jump_v
    variants({0x0262, 0x025c, 0x0261}),                         // 3c hart_super_v
    variants({0x0261, 0x0256, 0x0257}),                         // 3d hart_slam_v
    variants({0x026a, 0x026b, 0x026c, 0x0271}),                 // 3e razor_medium_pain
    variants({0x0267, 0x0268, 0x0269, 0x026f}),                 // 3f razor_face_hit
    variants({0x0272, 0x0273, 0x0274}),                         // 40 razor_medium_effort
    variants({0x0275, 0x0276, 0x0277, 0x0279}),                 // 41 razor_double_effort
    variants({0x0099, 0x009a}),                                 // 42 bam_mult_fire_hits
};

constexpr const Variants *random_variants(unsigned index)
{
    return index < kRandomVariants.size() ? &kRandomVariants[index] : nullptr;
}
} // namespace wwf::game::sound_data
