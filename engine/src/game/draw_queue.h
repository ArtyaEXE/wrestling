#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::game {

// The packed byte layout preserves old snapshots and supports bit-addressed
// reference code. Producers and the renderer exchange whole commands.
struct DrawCommand {
    static constexpr unsigned pairs = 6, byte_size = pairs * 4, bits = byte_size * 8;
    enum Pair { control, source, position, size, palette, scale };
    std::array<uint8_t, byte_size> bytes{};

    DrawCommand() = default;
    DrawCommand(uint32_t control, uint32_t source, uint32_t position, uint32_t size,
                uint32_t palette, uint32_t scale)
    {
        set(Pair::control, control);
        set(Pair::source, source);
        set(Pair::position, position);
        set(Pair::size, size);
        set(Pair::palette, palette);
        set(Pair::scale, scale);
    }

    uint32_t get(Pair field) const
    {
        uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= uint32_t(bytes[field * 4 + i]) << (i * 8);
        return value;
    }

    void set(Pair field, uint32_t value)
    {
        for (unsigned i = 0; i < 4; ++i) bytes[field * 4 + i] = static_cast<uint8_t>(value >> (i * 8));
    }

    std::array<uint16_t, pairs * 2> words() const
    {
        std::array<uint16_t, pairs * 2> result;
        for (unsigned i = 0; i < result.size(); ++i)
            result[i] = uint16_t(bytes[2 * i]) | (uint16_t(bytes[2 * i + 1]) << 8);
        return result;
    }
};

struct DrawQueue {
    static constexpr unsigned frame_capacity = 488, manual_capacity = 350;
    static constexpr unsigned capacity = frame_capacity + manual_capacity;
    static constexpr size_t byte_size = capacity * DrawCommand::byte_size;
    std::array<DrawCommand, capacity> commands;
    std::array<uint8_t, 4> manual_cursor_image{};
    unsigned next = 0, submitted = 0;
    bool active = false;

    unsigned pending() const { return submitted - next; }
    uint32_t legacy_count() const { return pending() - 1u; }

    DrawCommand &frame_command(unsigned index) { return commands[frame_capacity - 1 - index]; }
    DrawCommand &manual_command(unsigned index) { return commands[capacity - 1 - index]; }
    uint8_t *data() { return reinterpret_cast<uint8_t *>(&commands); }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(&commands); }

    uint32_t manual_cursor() const
    {
        uint32_t cursor = 0;
        for (unsigned i = 0; i < manual_cursor_image.size(); ++i)
            cursor |= uint32_t(manual_cursor_image[i]) << (i * 8);
        return cursor;
    }

    void set_manual_cursor(uint32_t cursor)
    {
        for (unsigned i = 0; i < manual_cursor_image.size(); ++i)
            manual_cursor_image[i] = static_cast<uint8_t>(cursor >> (i * 8));
    }
};

static_assert(sizeof(DrawCommand) == DrawCommand::byte_size);
static_assert(sizeof(DrawQueue::commands) == DrawQueue::byte_size);

} // namespace wwf::game
