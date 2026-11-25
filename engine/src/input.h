// Engine-side input: what the players do, independent of how the arcade board wired it.
#pragma once
#include <cstdint>

namespace wwf {

enum Button : uint16_t {
    BTN_UP = 1 << 0,
    BTN_DOWN = 1 << 1,
    BTN_LEFT = 1 << 2,
    BTN_RIGHT = 1 << 3,
    BTN_PUNCH = 1 << 4,
    BTN_BLOCK = 1 << 5,
    BTN_SUPER_PUNCH = 1 << 6,
    BTN_KICK = 1 << 7,
    BTN_SUPER_KICK = 1 << 8,
    BTN_START = 1 << 9,
};

struct ArcadeInput {
    uint16_t player[2] = {0, 0};  // Button bits per player
    bool coin1 = false, coin2 = false;
    bool test = false, service = false;
};

// Reads the keyboard (default layout: P1 arrows/A S D F R, 1, Space; P2 IJKL/G H ; ' P, 2, \).
// Run = punch + kick, as on the cabinet.
ArcadeInput read_keyboard();

// "punch1", "up2", "coin1", "start1+up1", ... -> sets bits/flags in `in`. Returns false on an unknown name.
bool apply_action_names(const char *names, ArcadeInput &in);

}  // namespace wwf
