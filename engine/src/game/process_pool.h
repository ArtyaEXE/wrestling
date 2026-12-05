#pragma once

#include "game/process_frame.h"
#include "game/little_endian.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::game {

struct ProcessContext {
    uint32_t stack = 0, a11 = 0, a10 = 0, a9 = 0, a8 = 0, wake = 0;
};

struct ProcessSlot {
    uint32_t next = 0;
    uint16_t id = 0, ticks = 0;
    ProcessContext context;
    std::optional<CrowdContinuation> crowd_continuation;
    std::optional<RoundSlideContinuation> round_slide;
    std::optional<PresentationContinuation> presentation;
    std::optional<MatchFlowContinuation> match_flow;
    std::optional<ButtonWaitContinuation> button_wait;
    // The outer screen and at most one nested effect keep independent returns.
    static constexpr unsigned attract_depth = 2;
    std::array<AttractContinuation, attract_depth> attract_returns{};
    unsigned attract_count = 0;
    // The board's round taunt reads PLYR_TYPE from the normal process slot it reuses.
    LittleEndian<uint32_t> round_taunt_word;

    template<class State> State *presentation_if()
    {
        return presentation ? std::get_if<State>(&*presentation) : nullptr;
    }

    void clear_continuations()
    {
        crowd_continuation.reset();
        round_slide.reset();
        presentation.reset();
        match_flow.reset();
        button_wait.reset();
        attract_count = 0;
    }

    static constexpr size_t bytes = 32;
    static constexpr size_t stack_offset = 8, wake_offset = 28;
    using Image = std::array<uint8_t, bytes>;

    Image image() const
    {
        const std::array<uint32_t, 8> words{next, uint32_t(id) | (uint32_t(ticks) << 16), context.stack,
            context.a11, context.a10, context.a9, context.a8, context.wake};
        Image encoded;
        for (size_t i = 0; i < words.size(); ++i)
            for (size_t byte = 0; byte < 4; ++byte)
                encoded[i * 4 + byte] = static_cast<uint8_t>(words[i] >> (8 * byte));
        return encoded;
    }

    void restore(const uint8_t *encoded)
    {
        const auto word = [&](size_t offset) {
            return uint32_t(encoded[offset]) | (uint32_t(encoded[offset + 1]) << 8) |
                (uint32_t(encoded[offset + 2]) << 16) | (uint32_t(encoded[offset + 3]) << 24);
        };
        next = word(0);
        id = static_cast<uint16_t>(word(4));
        ticks = static_cast<uint16_t>(word(4) >> 16);
        const auto wake = word(wake_offset);
        if (context.wake != wake) clear_continuations();
        context = {word(stack_offset), word(12), word(16), word(20), word(24), wake};
    }
};

struct ProcessPool {
    // Slot counts and order in the legacy image, shared by save/load and the RAM adaptor.
    static constexpr unsigned normal_count = 150, special_count = 7;
    static constexpr uint32_t normal_stride = 0x600, special_stride = 0x1380; // bits
    static constexpr uint32_t normal_bits = normal_count * normal_stride, special_bits = special_count * special_stride;
    static constexpr size_t head_bytes = 12;
    static constexpr unsigned count = normal_count + special_count;
    std::array<uint32_t, 3> heads{};
    std::array<ProcessSlot, count> slots{};

    static unsigned index_at(uint32_t offset)
    {
        if (offset < normal_bits) return offset / normal_stride;
        offset -= normal_bits;
        if (offset < special_bits) return normal_count + offset / special_stride;
        return count;
    }

    static uint32_t offset_of(unsigned index)
    {
        return index < normal_count ? index * normal_stride : normal_bits + (index - normal_count) * special_stride;
    }

    std::array<uint8_t, head_bytes> head_image() const
    {
        std::array<uint8_t, head_bytes> encoded;
        for (size_t i = 0; i < heads.size(); ++i)
            for (size_t byte = 0; byte < 4; ++byte)
                encoded[i * 4 + byte] = static_cast<uint8_t>(heads[i] >> (8 * byte));
        return encoded;
    }

    void restore_heads(const uint8_t *encoded)
    {
        for (auto &head : heads) {
            head = uint32_t(encoded[0]) | (uint32_t(encoded[1]) << 8) |
                (uint32_t(encoded[2]) << 16) | (uint32_t(encoded[3]) << 24);
            encoded += 4;
        }
    }
};

} // namespace wwf::game
