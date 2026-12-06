// The interrupted continuation the frame cycle carries across the display interrupt: where the game resumes,
// the stack it resumes on, the status word and the registers the original's interrupt saves. The frame
// handler (game/dirq.cpp) works on this record; the game's execution layer (game/execution.cpp) captures it
// from, and applies it back to, the running continuation.
#pragma once
#include <array>
#include <cstdint>

namespace wwf::game {

// The interrupted game continuation. pc/sp/status are the processor fields at the frame boundary (captured
// and applied by game/execution.cpp, the layer that owns the running continuation); regs is the handler's
// saved B0-B7, B11, A0-A14 set.
struct InterruptState {
    uint32_t pc = 0;
    uint32_t sp = 0;
    uint32_t status = 0;
    std::array<uint32_t, 24> regs{};
};

}  // namespace wwf::game
