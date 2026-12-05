// The display state helpers, moved out of the machine's display methods.
#include "game/display_state.h"

#include "xlat/eq.h"

#include <algorithm>

namespace wwf::game {

namespace {
constexpr uint16_t kPalEnb = 0x0800;  // SYSCTRL: 1 = the CPU reaches the pixel plane, 0 = the palette plane
}

void prepare_display_window(machine::Machine &m, uint16_t top, uint16_t bottom)
{
    m.win_t = m.dma[12] = top;
    m.win_b = m.dma[13] = bottom;
    m.dma[15] = 32;
}

void reset_display_output(machine::Machine &m, bool erase)
{
    m.dma[1] = 0;  // stop_display_commands
    m.cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
    m.cmapsel = m.dma[8] = m.dma[14] = 0;
    m.win_l = 0;
    m.win_r = machine::kBitmapW - 1;
    constexpr int rows = eq::sys::SCRNE / (8 * machine::kBitmapW);
    static_assert(eq::sys::ERASECOL == 0);
    prepare_display_window(m, 0, rows - 3);
    m.dma[15] = 0x30;
    m.dma[10] = m.dma[11] = video::kScale1x;
    if (!erase) return;
    if (m.sysctrl & kPalEnb) m.screen.erase_rows(0, rows);
    else {
        // Diagnostic palette-plane writes preserve the color byte.
        const auto end = m.fb.begin() + rows * machine::kBitmapW;
        for (auto pixel = m.fb.begin(); pixel != end; ++pixel) *pixel &= 0xff;
    }
}

void submit_draw(machine::Machine &m, const DrawCommand &command)
{
    const auto words = command.words();
    std::copy(words.begin(), words.end(), m.dma);
    if (m.dma_draw) m.dma_draw(m.user, words.data());
    else m.cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
}

void stop_display_commands(machine::Machine &m)
{
    m.dma[1] = 0;
    m.cpu.io[0x12] &= static_cast<uint16_t>(~GSP_INT_X1);
}

void show_display_page(machine::Machine &m, uint16_t start, bool latch_scanline)
{
    m.cpu.io[9] = start;
    if (latch_scanline) m.cpu.io[0x1e] = start;
    m.screen.show(start);
}

}  // namespace wwf::game
