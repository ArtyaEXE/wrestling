#pragma once

#include "audio/event.h"
#include "game/training.h"

#include <cstring>
#include <string_view>
#include <vector>

namespace wwf::game {

struct CoreSnapshotTail {
    uint64_t sound_hash = 0;
    int display_row = 0;
    std::vector<audio::SoundEvent> sound_events;
    TrainingState training;

    bool read(std::string_view bytes, bool training_enabled)
    {
        const auto get = [&](auto &value) {
            if (bytes.size() < sizeof value) return false;
            std::memcpy(&value, bytes.data(), sizeof value);
            bytes.remove_prefix(sizeof value);
            return true;
        };
        uint32_t count = 0;
        if (!get(sound_hash) || !get(display_row) || static_cast<unsigned>(display_row) > 511 ||
            !get(count) || count > bytes.size() / sizeof(int)) return false;
        sound_events.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            int value;
            if (!get(value)) return false;
            sound_events.push_back({audio::SoundEvent::port_byte, value});
        }
        // Snapshots before the training mode have no training data after the sound queue.
        return !training_enabled || bytes.empty() || get(training);
    }
};

}  // namespace wwf::game
