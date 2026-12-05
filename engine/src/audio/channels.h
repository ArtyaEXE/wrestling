#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::audio {

enum class ChannelField { priority, duration, script, sound };

// A tune's continuation is stored as its original address for FWM3 compatibility.
struct Channels {
    static constexpr size_t count = 4;
    static constexpr size_t stride = 10;
    static constexpr size_t bytes = count * stride;
    using Image = std::array<uint8_t, bytes>;

    static constexpr size_t offset(ChannelField field)
    {
        switch (field) {
        case ChannelField::priority: return 0;
        case ChannelField::duration: return 2;
        case ChannelField::script: return 4;
        case ChannelField::sound: return 8;
        }
        return 0;
    }

    uint32_t read(size_t index, ChannelField field) const
    {
        const auto &track = tracks_[index];
        switch (field) {
        case ChannelField::priority: return track.priority;
        case ChannelField::duration: return track.duration;
        case ChannelField::script: return track.script;
        case ChannelField::sound: return track.sound;
        }
        return 0;
    }

    void write(size_t index, ChannelField field, uint32_t value)
    {
        auto &track = tracks_[index];
        switch (field) {
        case ChannelField::priority: track.priority = static_cast<uint16_t>(value); break;
        case ChannelField::duration: track.duration = static_cast<uint16_t>(value); break;
        case ChannelField::script: track.script = value; break;
        case ChannelField::sound: track.sound = static_cast<uint16_t>(value); break;
        }
    }

    Image image() const
    {
        Image encoded{};
        auto put = [&](size_t offset, uint32_t value, unsigned width) {
            for (unsigned i = 0; i < width; ++i) encoded[offset + i] = static_cast<uint8_t>(value >> (8 * i));
        };
        for (size_t i = 0; i < tracks_.size(); ++i) {
            const size_t base = i * stride;
            const auto &track = tracks_[i];
            put(base, track.priority, 2);
            put(base + 2, track.duration, 2);
            put(base + 4, track.script, 4);
            put(base + 8, track.sound, 2);
        }
        return encoded;
    }

    void restore(const uint8_t *encoded)
    {
        auto get = [&](size_t offset, unsigned width) {
            uint32_t value = 0;
            for (unsigned i = 0; i < width; ++i) value |= uint32_t(encoded[offset + i]) << (8 * i);
            return value;
        };
        for (size_t i = 0; i < tracks_.size(); ++i) {
            const size_t base = i * stride;
            tracks_[i] = {get(base + 4, 4), static_cast<uint16_t>(get(base, 2)),
                          static_cast<uint16_t>(get(base + 2, 2)), static_cast<uint16_t>(get(base + 8, 2))};
        }
    }

    void clear_for_attract()
    {
        const auto retained_sound = tracks_.back().sound;
        tracks_ = {};
        tracks_.back().sound = retained_sound;
    }

private:
    struct Track {
        uint32_t script = 0;
        uint16_t priority = 0, duration = 0, sound = 0;
    };
    std::array<Track, count> tracks_{};
};

} // namespace wwf::audio
