// The FILL instruction's two modes, moved out of the machine's gsp_fill. The reference keeps its
// copy; the game's goes through game::write_device, and the paired runs compare the result.
#include "game/vram.h"

#include "game/io_access.h"

#include <algorithm>

namespace wwf::game {

namespace {

constexpr int kBitmapW = machine::kBitmapW, kBitmapH = machine::kBitmapH;

int xy_x(uint32_t v) { return static_cast<int16_t>(v & 0xFFFF); }
int xy_y(uint32_t v) { return static_cast<int16_t>(v >> 16); }

// A pixel the CPU draws: the color byte under the palette of the DMA's palette register.
uint16_t cpu_pixel(const machine::Machine &m, uint32_t color) { return static_cast<uint16_t>((m.dma[8] & 0xFF) << 8 | (color & 0xFF)); }

void put_px(machine::Machine &m, int x, int y, uint16_t v)
{
    if (x >= 0 && x < kBitmapW && y >= 0 && y < kBitmapH) m.fb[static_cast<size_t>(y) * kBitmapW + x] = v;
}

}  // namespace

void fill_region(machine::Machine &m, int xy, uint32_t daddr, uint32_t pitch, uint32_t dydx, uint32_t color,
                 bool shift_register, int psize)
{
    const int dx = static_cast<int>(dydx & 0xFFFF), dy = static_cast<int>(dydx >> 16);
    if (xy) {
        const uint16_t px = cpu_pixel(m, color);
        for (int y = 0; y < dy; y++)
            for (int x = 0; x < dx; x++) put_px(m, xy_x(daddr) + x, xy_y(daddr) + y, px);
        return;
    }
    if (shift_register) {
        // The VRAM shift-register mode (DPYCTL SRT): each write copies the erase line into whole rows
        // of `pitch` bits - the page erase of the display interrupt (to 0).
        const int lines = static_cast<int>(pitch / 4096u);
        int row = static_cast<int>(daddr >> 12), n = dy * (lines ? lines : 1);
        if (row < 0) {
            n += row;
            row = 0;
        }
        if (row + n > kBitmapH) n = kBitmapH - row;
        if (n > 0) std::fill(m.fb.begin() + static_cast<size_t>(row) * kBitmapW,
                             m.fb.begin() + static_cast<size_t>(row + n) * kBitmapW, 0);
        return;
    }
    for (int y = 0; y < dy; y++)
        for (int x = 0; x < dx; x++)
            write_device(m, daddr + static_cast<uint32_t>(y) * pitch + static_cast<uint32_t>(x * psize), psize, color);
}

}  // namespace wwf::game
