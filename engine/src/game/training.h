#pragma once
#include <array>
#include <cstdint>

namespace wwf::game {
// The plate, eight glyphs, and four glow/shadow sprites are part of a mid-prompt quick save.
struct TrainingState {
    uint32_t player_mask = 0;
    uint32_t direction = 0;
    uint32_t plate = 0;
    std::array<uint32_t, 8> letters{};
    std::array<uint32_t, 4> surround{}; // two glow halves, then two shadow halves
    void clear_prompt() { plate = direction = 0; letters = {}; surround = {}; }
};
inline TrainingState *training = nullptr;
inline bool training_match() { return training && training->player_mask; }
// TRAINING in the main menu: the play mode question of the one-player game picks training at once.
inline bool training_requested = false;
constexpr int kFullCombo = 16;
}
