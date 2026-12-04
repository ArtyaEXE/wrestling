#pragma once

#include "video/screen.h"
#include <optional>

namespace wwf::video {
struct ScreenSnapshot {
    uint8_t *colors;
    uint8_t *palettes;
    unsigned stride;
};

uint16_t copy_transition_pair(Surface bitmap, unsigned source, unsigned destination);
void capture_transition_page(Surface bitmap, unsigned source_row, ScreenSnapshot snapshot);
struct ScaleDraw {
    std::optional<uint16_t> palette_latch;
    bool clear_b0;
};
ScaleDraw draw_transition_scale(Surface bitmap, unsigned target_row, ScreenSnapshot snapshot, unsigned scale);
} // namespace wwf::video
