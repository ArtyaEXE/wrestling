#pragma once

#include "game/little_endian.h"

namespace wwf::game {

enum class FrameWord { sky, flip_mode, elapsed, interrupt_count, drawing, page, rolling };

struct FrameTiming {
    using Word = LittleEndian<uint16_t>;
    // Former contiguous words IRQSKYE through dirqdraw.
    static constexpr unsigned count = static_cast<unsigned>(FrameWord::page);
    static constexpr size_t bytes = count * sizeof(Word);
    std::array<Word, count> state;
    Word page, rolling;

    Word &word(FrameWord field)
    {
        if (field == FrameWord::page) return page;
        if (field == FrameWord::rolling) return rolling;
        return state[static_cast<unsigned>(field)];
    }

    uint8_t *data() { return reinterpret_cast<uint8_t *>(&state); }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(&state); }
};
static_assert(sizeof(FrameTiming::state) == FrameTiming::bytes);

} // namespace wwf::game
