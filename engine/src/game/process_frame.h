#pragma once
#include <cstdint>

namespace wwf::game {
// Current owner of the main process pass. RAM stack depth remains visible to the RNG.
struct ProcessFrame {
    enum Phase { disabled, external, dispatching, waiting };
    Phase phase = disabled;
    uint32_t return_slot = 0;
    uint32_t legacy_return = 0;

    bool owns_queue() const { return phase == dispatching || phase == waiting; }
};
}
