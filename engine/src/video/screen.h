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

// The wide picture: 16:9 at the classic picture's height and pixel size, the classic picture centered in it. The extra
// columns each side are drawn from the arena descriptions the game hands the blitter (game/display.cpp records them
// before the classic clip, core_machine.cpp draws them). A bitmap column x lands at wide column x + kWideX.
constexpr int kWideW = kScreenW * 4 / 3;            // 533: the classic picture's 4:3 area widened to 16:9
constexpr int kWideH = kScreenH;
constexpr int kWideLeft = (kWideW - kScreenW) / 2;  // 66: the classic picture's left edge in the wide picture
constexpr int kWideX = kWideLeft - kScreenX;        // +10: a bitmap x in the wide picture (its left edge is -kWideX)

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
    void to_argb(uint32_t *out, int pitch = kScreenW, int first_column = 0) const;
};

// Keep the board's picture at its original size and continue its edge pixels across the wider canvas.
void extend_classic_edges(uint32_t *wide);
void widen_classic_picture(const uint32_t *classic, uint32_t *wide);

// The wide picture, kWideW x kWideH pixels (palette << 8 | color, a row at a time), to 0xAARRGGBB. The palette works
// like the shown picture's: each pixel's color from the color RAM, palettes 128 and up show black.
void wide_to_argb(const uint16_t *px, const uint16_t *colors, uint32_t *out);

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
