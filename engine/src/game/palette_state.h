#pragma once

#include "game/little_endian.h"

namespace wwf::game {

struct PendingPalette {
    LittleEndian<uint16_t> count;
    LittleEndian<uint32_t> source;
    LittleEndian<uint16_t> destination;
};

struct PaletteState {
    static constexpr unsigned banks = 80, capacity = 60;
    std::array<LittleEndian<uint32_t>, banks> loaded;
    std::array<PendingPalette, capacity> pending;
    static constexpr size_t bytes = sizeof(loaded) + sizeof(pending);

    uint8_t *data() { return reinterpret_cast<uint8_t *>(this); }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(this); }
};

static_assert(sizeof(PendingPalette) == 8);
static_assert(sizeof(PaletteState) == PaletteState::bytes);

} // namespace wwf::game
