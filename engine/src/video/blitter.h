// The engine's picture: the board's bitmap of palette-indexed pixels and its blitter (the DMA2 of the Wolf Unit, as
// the game uses it). Hardware-independent: callers hand it a blit, it draws into a Surface.
//
// The bitmap is 512 pixels wide; rows 0..255 are display page 0, rows 256..511 page 1 (the rows from 512 on exist
// only for the power-up test). Each pixel is `palette << 8 | color`; colors come from the color RAM (32K entries,
// xRRRRRGGGGGBBBBB) when the picture is shown, so palette effects need no redraw.
#pragma once
#include <cstdint>

namespace wwf::video {

constexpr int kBitmapW = 512;
constexpr int kBitmapH = 1024;
constexpr int kColors = 128 * 256;

// Write modes of a blit (DMA control word, orig/SYS.EQU DMAWZ...): what a zero / non-zero source pixel becomes.
enum : uint16_t {
    kWriteZero = 0x0001,      // zero pixels: palette | 0
    kWriteNonZero = 0x0002,   // non-zero pixels: palette | pixel
    kConstZero = 0x0004,      // zero pixels: palette | constant color (wins over kWriteZero)
    kConstNonZero = 0x0008,   // non-zero pixels: palette | constant color (wins over kWriteNonZero)
    kFlipH = 0x0010,
    kFlipV = 0x0020,
};
constexpr uint16_t kScale1x = 0x100;  // 8.8 scale: 1:1; larger values shrink

// Source pixels: `height` rows of `stride` bytes, each byte a color index; `mask` keeps the image's bits per pixel.
struct Source {
    const uint8_t *pixels = nullptr;
    int width = 0, height = 0, stride = 0;
    uint8_t mask = 0xFF;
};

struct Surface {
    uint16_t *px = nullptr;
    int w = 0, h = 0;  // pixels; a row is w pixels
};

// Inclusive clip window in bitmap pixels.
struct Window {
    int l = 0, t = 0, r = kBitmapW - 1, b = kBitmapH - 1;
};

struct Blit {
    Source src;
    int src_x = 0, src_y = 0, src_w = 0, src_h = 0;  // the part of the image drawn (0 x 0 = all of it)
    int x = 0, y = 0;                                // bitmap position of the drawn rectangle's top left
    uint16_t ctrl = 0;                               // write mode and flips
    uint16_t pal = 0;                                // palette register: palette number in bits 8..14
    uint16_t color = 0;                              // constant color (low byte)
    uint16_t scale_x = kScale1x, scale_y = kScale1x;
};

struct Rect {
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;  // inclusive; empty when x1 < x0
    bool empty() const { return x1 < x0 || y1 < y0; }
};

// Pixels a run of n source pixels covers at this scale.
int scaled_size(int n, uint16_t scale);

// The destination rectangle a blit writes (clipped to the window and the surface); empty if it draws nothing.
Rect blit_rect(const Surface &dst, const Window &win, const Blit &b);

// Draws the blit. Each destination pixel samples the source at its center (scaled), flips mirror the source.
void blit(const Surface &dst, const Window &win, const Blit &b);

}  // namespace wwf::video
