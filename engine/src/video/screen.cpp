#include "video/screen.h"

#include <algorithm>
#include <vector>

namespace wwf::video {

void Screen::erase_rows(int row, int count)
{
    if (row < 0) {
        count += row;
        row = 0;
    }
    count = std::min(count, bitmap.h - row);
    if (count <= 0) return;
    std::fill(bitmap.px + static_cast<size_t>(row) * bitmap.w, bitmap.px + static_cast<size_t>(row + count) * bitmap.w,
              uint16_t{0});
}

void Screen::to_argb(uint32_t *out, int pitch, int first_column) const
{
    static thread_local std::vector<uint32_t> table(kColors);
    for (int i = 0; i < kColors; i++) table[i] = argb_of(colors[i]);
    const uint32_t black = 0xFF000000u;
    for (int y = 0; y < kScreenH; y++) {
        uint32_t *dst = out + static_cast<size_t>(y) * pitch;
        const int sy = start_row + y;
        if (sy >= bitmap.h) {
            std::fill(dst + first_column, dst + kScreenW, table[0]);
            continue;
        }
        const uint16_t *src = bitmap.px + static_cast<size_t>(sy) * bitmap.w + kScreenX;
        for (int x = first_column; x < kScreenW; x++) dst[x] = (src[x] & 0x8000) ? black : table[src[x]];
    }
}

void extend_classic_edges(uint32_t *wide)
{
    for (int y = 0; y < kScreenH; ++y) {
        auto *row = wide + static_cast<size_t>(y) * kWideW;
        std::fill(row, row + kWideLeft, row[kWideLeft]);
        std::fill(row + kWideLeft + kScreenW, row + kWideW, row[kWideLeft + kScreenW - 1]);
    }
}

void widen_classic_picture(const uint32_t *classic, uint32_t *wide)
{
    for (int y = 0; y < kScreenH; ++y)
        std::copy_n(classic + y * kScreenW, kScreenW, wide + y * kWideW + kWideLeft);
    extend_classic_edges(wide);
}

void wide_to_argb(const uint16_t *px, const uint16_t *colors, uint32_t *out)
{
    static thread_local std::vector<uint32_t> table(kColors);
    for (int i = 0; i < kColors; i++) table[i] = argb_of(colors[i]);
    const size_t n = static_cast<size_t>(kWideW) * kWideH;
    for (size_t i = 0; i < n; i++) out[i] = (px[i] & 0x8000) ? 0xFF000000u : table[px[i]];
}

}  // namespace wwf::video
