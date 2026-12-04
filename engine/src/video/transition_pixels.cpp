#include "video/transition_pixels.h"

namespace wwf::video {
namespace {
void write_pair(uint16_t *destination, uint8_t first, uint8_t second, uint8_t palette)
{
    // A packed pixel write uses the first palette byte for both pixels.
    const auto bank = static_cast<uint16_t>(palette << 8);
    destination[0] = bank | first;
    destination[1] = bank | second;
}

struct ScaleLayout {
    unsigned step, pairs, x, y, group;
};

ScaleLayout scale_layout(unsigned scale)
{
    if (scale < 0x168) return {0x140, 160, 40, 25, 4};
    if (scale < 0x190) return {0x180, 132, 68, 42, 2};
    return {scale, (200 * 256 + scale - 1) / scale, 200 - 2 * (100 * 256 / scale),
            127 - 127 * 256 / scale, 0};
}
} // namespace

uint16_t copy_transition_pair(Surface bitmap, unsigned source, unsigned destination)
{
    const auto first = bitmap.px[source], second = bitmap.px[source + 1];
    const auto palette = static_cast<uint8_t>(first >> 8);
    write_pair(bitmap.px + destination, static_cast<uint8_t>(first), static_cast<uint8_t>(second), palette);
    return static_cast<uint16_t>((second & 0xff00) | palette);
}

void capture_transition_page(Surface bitmap, unsigned source_row, ScreenSnapshot snapshot)
{
    for (unsigned y = 0; y < kScreenH; ++y) {
        const auto *source = bitmap.px + (source_row + y) * bitmap.w + kScreenX;
        const auto target = y * snapshot.stride;
        for (unsigned x = 0; x < kScreenW; ++x) {
            snapshot.colors[target + x] = static_cast<uint8_t>(source[x]);
            snapshot.palettes[target + x] = static_cast<uint8_t>(source[x] >> 8);
        }
    }
}

ScaleDraw draw_transition_scale(Surface bitmap, unsigned target_row, ScreenSnapshot snapshot, unsigned scale)
{
    const auto layout = scale_layout(scale);
    auto *target = bitmap.px + (target_row + layout.y) * bitmap.w + kScreenX + layout.x;
    std::optional<uint16_t> palette_latch;
    for (unsigned source_y = 0; source_y < kScreenH * 256; source_y += layout.step) {
        const auto row = (source_y >> 8) * snapshot.stride;
        for (unsigned pair = 0; pair < layout.pairs; ++pair) {
            const auto column = layout.group ? pair + pair / layout.group : (pair * layout.step) >> 8;
            const auto offset = row + 2 * column;
            const auto palette = snapshot.palettes[offset];
            write_pair(target + 2 * pair, snapshot.colors[offset], snapshot.colors[offset + 1], palette);
            palette_latch = static_cast<uint16_t>(snapshot.palettes[offset + 1] << 8 | palette);
        }
        target += bitmap.w;
    }
    return {palette_latch, layout.group != 0};
}
} // namespace wwf::video
