#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::audio {

struct Commentary {
    struct Speaker { uint16_t channel = 0, duration = 0; };
    static constexpr size_t speaker_count = 3;
    static constexpr size_t history_count = 4;
    static constexpr size_t clip_count = 40;

    // Offsets stay relative to their own arrays. Unaligned or out-of-range
    // offsets from old snapshots can still round-trip exactly.
    struct Position {
        uint32_t bits = 0;
        bool in(size_t count) const { return bits < count * 16 && (bits & 15u) == 0; }
        size_t index() const { return bits / 16; }
        bool advance(size_t count)
        {
            bits += 16;
            const bool wrapped = bits == count * 16;
            if (wrapped) bits = 0;
            return wrapped;
        }
    };

    std::array<Speaker, speaker_count> speakers{};
    uint16_t suppressed = 0;
    std::array<uint16_t, history_count> history{};
    Position last_phrase;
    uint16_t repeat = 0;
    std::array<uint16_t, clip_count> clips{};
    Position tail, head;
    uint16_t looping_channel = 0;
};

} // namespace wwf::audio
