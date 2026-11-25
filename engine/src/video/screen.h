// The engine's screen: what the game draws into (the bitmap of the blitter, see blitter.h), its color RAM, and which
// bitmap row the shown picture starts at. The game drives it through the display interrupt (pages shown and erased),
// the palette transfer and the DMA; the engine turns it into the picture on the monitor.
#pragma once
#include <cstdint>

#include "video/blitter.h"

namespace wwf::video {

constexpr int kScreenW = 400;   // the shown picture
constexpr int kScreenH = 254;
constexpr int kScreenX = 56;    // its left edge in the bitmap (SCRNXP)

struct Screen {
    Surface bitmap;              // kBitmapW x kBitmapH, palette << 8 | color
    uint16_t *colors = nullptr;  // kColors entries, xRRRRRGGGGGBBBBB
    int start_row = 0;           // the bitmap row at the top of the shown picture

    // The display start the game sets (the board's DPYSTRT word): the shown picture starts at row (~value >> 4) & 511.
    void show(uint16_t display_start) { start_row = static_cast<int>(static_cast<uint16_t>(~display_start) >> 4) & 511; }
    static int row_of(uint16_t display_start) { return static_cast<int>(static_cast<uint16_t>(~display_start) >> 4) & 511; }
    // Rows set to pixel 0 (palette 0, color 0: the erase color the game keeps there).
    void erase_rows(int row, int count);
    void set_color(uint32_t index, uint16_t value) { colors[index & (kColors - 1)] = value & 0x7FFF; }
    // The shown picture, kScreenW x kScreenH, 0xAARRGGBB: each pixel's color from the color RAM (5 bits a channel
    // widened to 8); palettes 128 and up show black; rows past the bitmap show color 0.
    void to_argb(uint32_t *out) const;
};

// 15-bit color (xRRRRRGGGGGBBBBB) to 0xAARRGGBB.
inline uint32_t argb_of(uint16_t c)
{
    uint32_t r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31;
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

}  // namespace wwf::video
