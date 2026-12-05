#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace wwf::game {

// Byte-aligned integer for records also read by the old bit-addressed ABI.
template<class UInt> struct LittleEndian {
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

} // namespace wwf::game
