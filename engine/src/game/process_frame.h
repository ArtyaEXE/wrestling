#pragma once
#include <cstdint>
#include <optional>

namespace wwf::game {
// Current owner of the main process pass. RAM stack depth remains visible to the RNG.
struct ProcessFrame {
    enum Phase { disabled, external, dispatching, waiting };
    Phase phase = disabled;
    uint32_t return_slot = 0;
    uint32_t legacy_return = 0;
    // A screen can wait inside a running process while the main queue still owns its stack slot.
    std::optional<uint32_t> display_timer;

    bool owns_queue() const { return phase == dispatching || phase == waiting; }
};
}
