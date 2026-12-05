#pragma once

#include "audio/channels.h"
#include "audio/commentary.h"
#include <algorithm>

namespace wwf::audio {

struct GameplayAudio {
    Channels channels;
    Commentary commentary;

    // The old sound RAM layout used only to import or project compatible state.
    static constexpr size_t speakers = Channels::bytes;
    static constexpr size_t mute = speakers + Commentary::speaker_count * 4;
    static constexpr size_t history = mute + 2;
    static constexpr size_t history_cursor = history + Commentary::history_count * 2;
    static constexpr size_t repeat = history_cursor + 4;
    static constexpr size_t queue = repeat + 2;
    static constexpr size_t queue_tail = queue + Commentary::clip_count * 2;
    static constexpr size_t queue_head = queue_tail + 4;
    static constexpr size_t looping = queue_head + 4;
    static constexpr size_t bytes = looping + 2;
    using Image = std::array<uint8_t, bytes>;

    Image image(uint32_t legacy_base) const
    {
        Image encoded;
        const auto channel_image = channels.image();
        std::copy(channel_image.begin(), channel_image.end(), encoded.begin());
        size_t offset = Channels::bytes;
        const auto put = [&](uint32_t value, unsigned width) {
            for (unsigned i = 0; i < width; ++i) encoded[offset++] = static_cast<uint8_t>(value >> (8 * i));
        };
        visit(commentary, [&](uint16_t word) { put(word, 2); }, [&](Commentary::Position pos, size_t origin) {
            put(legacy_base + static_cast<uint32_t>(origin * 8) + pos.bits, 4);
        });
        return encoded;
    }

    void restore(uint32_t legacy_base, const uint8_t *encoded)
    {
        channels.restore(encoded);
        size_t offset = Channels::bytes;
        const auto get = [&](unsigned width) {
            uint32_t value = 0;
            for (unsigned i = 0; i < width; ++i) value |= uint32_t(encoded[offset++]) << (8 * i);
            return value;
        };
        visit(commentary, [&](uint16_t &word) { word = static_cast<uint16_t>(get(2)); },
              [&](Commentary::Position &pos, size_t origin) {
                  pos.bits = get(4) - legacy_base - static_cast<uint32_t>(origin * 8);
              });
    }

private:
    template<class State, class Word, class Cursor> static void visit(State &state, Word word, Cursor cursor)
    {
        for (auto &speaker : state.speakers) {
            word(speaker.channel);
            word(speaker.duration);
        }
        word(state.suppressed);
        for (auto &clip : state.history) word(clip);
        cursor(state.last_phrase, history);
        word(state.repeat);
        for (auto &clip : state.clips) word(clip);
        cursor(state.tail, queue);
        cursor(state.head, queue);
        word(state.looping_channel);
    }
};

} // namespace wwf::audio
