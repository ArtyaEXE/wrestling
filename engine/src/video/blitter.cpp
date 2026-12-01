#include "video/blitter.h"

#include <algorithm>
#include <vector>

namespace wwf::video {

namespace {

// The source rectangle a blit reads; false if it lies outside the image.
bool source_rect(const Blit &b, int &sx, int &sy, int &sw, int &sh)
{
    sx = b.src_x;
    sy = b.src_y;
    sw = b.src_w;
    sh = b.src_h;
    if (sw <= 0 || sh <= 0) {
        sx = sy = 0;
        sw = b.src.width;
        sh = b.src.height;
    }
    return sx >= 0 && sy >= 0 && sw > 0 && sh > 0 && sx + sw <= b.src.width && sy + sh <= b.src.height;
}

uint16_t or_1x(uint16_t s) { return s ? s : kScale1x; }

// The source pixel under destination offset i: the center of pixel i, (i + 1/2) * step, step = scale / 256 in 16.16.
inline int sample(int i, uint32_t step, int n)
{
    const int p = static_cast<int>((static_cast<uint64_t>(i) * step + step / 2) >> 16);
    return p < n ? p : n - 1;
}

}  // namespace

int scaled_size(int n, uint16_t scale)
{
    return static_cast<int>(static_cast<long long>(n) * kScale1x / or_1x(scale));
}

Rect blit_rect(const Surface &dst, const Window &win, const Blit &b)
{
    Rect r;
    int sx, sy, sw, sh;
    if (!source_rect(b, sx, sy, sw, sh)) return r;
    const int dw = scaled_size(sw, b.scale_x), dh = scaled_size(sh, b.scale_y);
    if (dw <= 0 || dh <= 0) return r;
    const int wl = std::clamp(win.l, 0, dst.w - 1), wr = std::clamp(win.r, 0, dst.w - 1);
    const int wt = std::clamp(win.t, 0, dst.h - 1), wb = std::clamp(win.b, 0, dst.h - 1);
    r.x0 = std::max(b.x, wl);
    r.y0 = std::max(b.y, wt);
    r.x1 = std::min(b.x + dw - 1, wr);
    r.y1 = std::min(b.y + dh - 1, wb);
    return r;
}

void blit(const Surface &dst, const Window &win, const Blit &b)
{
    const Rect r = blit_rect(dst, win, b);
    if (r.empty()) return;
    int sx, sy, sw, sh;
    source_rect(b, sx, sy, sw, sh);
    const uint32_t step_x = static_cast<uint32_t>(or_1x(b.scale_x)) << 8;
    const uint32_t step_y = static_cast<uint32_t>(or_1x(b.scale_y)) << 8;
    const uint16_t pal = b.pal & 0x7F00;
    const uint16_t cval = static_cast<uint16_t>(pal | (b.color & 0xFF));
    const bool flip_h = b.ctrl & kFlipH, flip_v = b.ctrl & kFlipV;
    // what a zero / non-zero source pixel writes: 0 = nothing, 1 = palette | pixel, 2 = the constant
    const int on_zero = (b.ctrl & kConstZero) ? 2 : (b.ctrl & kWriteZero) ? 1 : 0;
    const int on_pixel = (b.ctrl & kConstNonZero) ? 2 : (b.ctrl & kWriteNonZero) ? 1 : 0;
    if (!on_zero && !on_pixel) return;
    const uint8_t *base = b.src.pixels + static_cast<size_t>(sy) * b.src.stride + sx;
    const uint8_t mask = b.src.mask;
    const int n = r.x1 - r.x0 + 1;
    // the source column of each destination column: the same for every row (unscaled and unflipped: consecutive)
    const bool straight = step_x == 0x10000u && !flip_h;
    thread_local std::vector<int> cols;
    if (!straight) {
        cols.resize(static_cast<size_t>(n));
        for (int i = 0; i < n; i++) {
            int col = sample(r.x0 + i - b.x, step_x, sw);
            if (flip_h) col = sw - 1 - col;
            cols[static_cast<size_t>(i)] = col;
        }
    }
    const int first = r.x0 - b.x;  // straight: the source column of r.x0

    for (int y = r.y0; y <= r.y1; y++) {
        int row = sample(y - b.y, step_y, sh);
        if (flip_v) row = sh - 1 - row;
        const uint8_t *src = base + static_cast<size_t>(row) * b.src.stride;
        uint16_t *out = dst.px + static_cast<size_t>(y) * dst.w + r.x0;
        if (on_zero == 0 && on_pixel == 1) {  // the usual sprite: zero is transparent
            if (straight) {
                const uint8_t *s = src + first;
                for (int i = 0; i < n; i++)
                    if (const uint8_t p = s[i] & mask) out[i] = static_cast<uint16_t>(pal | p);
            } else {
                for (int i = 0; i < n; i++)
                    if (const uint8_t p = src[cols[static_cast<size_t>(i)]] & mask) out[i] = static_cast<uint16_t>(pal | p);
            }
            continue;
        }
        for (int i = 0; i < n; i++) {
            const uint8_t p = src[straight ? first + i : cols[static_cast<size_t>(i)]] & mask;
            const int mode = p ? on_pixel : on_zero;
            if (mode == 1) out[i] = static_cast<uint16_t>(pal | p);
            else if (mode == 2) out[i] = cval;
        }
    }
}

}  // namespace wwf::video
