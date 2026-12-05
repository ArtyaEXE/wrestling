#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::game {

// The compatibility view of a sprite uses little-endian bit fields, including
// fields starting at any bit within a sprite. Keep these integers byte-aligned
// so the view and the renderer can use the same storage.
template<class UInt> struct ObjectValue {
    std::array<uint8_t, sizeof(UInt)> bytes{};

    UInt get() const
    {
        uint32_t value = 0;
        for (size_t i = 0; i < bytes.size(); ++i) value |= uint32_t(bytes[i]) << (8 * i);
        return static_cast<UInt>(value);
    }

    void set(UInt value)
    {
        for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
    }
};

using ObjectWord = ObjectValue<uint16_t>;
using ObjectLong = ObjectValue<uint32_t>;

struct ObjectPosition {
    ObjectWord fraction, integer;

    uint32_t get() const { return uint32_t(fraction.get()) | (uint32_t(integer.get()) << 16); }
    void set(uint32_t value)
    {
        fraction.set(static_cast<uint16_t>(value));
        integer.set(static_cast<uint16_t>(value >> 16));
    }
};

struct SceneObject {
    ObjectLong next, velocity_x, velocity_y, velocity_z;
    ObjectPosition x, y, z;
    ObjectWord flags, control, source_offset;
    ObjectLong source, size;
    ObjectWord palette, color;
    ObjectLong image;
    ObjectWord id;
    ObjectLong owner, data, animation_x;
    std::array<uint8_t, 2> between_animation_and_misc{};
    ObjectWord misc, draw_x_offset, draw_y_offset;
    ObjectLong scale;

    uint32_t draw_offset() const { return uint32_t(draw_x_offset.get()) | (uint32_t(draw_y_offset.get()) << 16); }
};

struct ObjectPool {
    static constexpr unsigned count = 350;
    static constexpr size_t slot_bytes = 76;
    static constexpr size_t bytes = count * slot_bytes;
    enum List { foreground, free, background };

    std::array<ObjectLong, 3> heads;
    std::array<SceneObject, count> slots;

    uint8_t *data() { return reinterpret_cast<uint8_t *>(&slots); }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(&slots); }
    uint8_t *head_data() { return reinterpret_cast<uint8_t *>(&heads); }
    const uint8_t *head_data() const { return reinterpret_cast<const uint8_t *>(&heads); }
    static constexpr size_t head_bytes = 12;
};

static_assert(sizeof(SceneObject) == ObjectPool::slot_bytes && alignof(SceneObject) == 1);
static_assert(sizeof(ObjectPool::slots) == ObjectPool::bytes && sizeof(ObjectPool::heads) == ObjectPool::head_bytes);

} // namespace wwf::game
