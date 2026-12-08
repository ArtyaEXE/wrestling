#pragma once

#include "game/select_backdrop.h"
#include "xlat/eq.h"

namespace wwf::game {

inline void draw_wide_bars(const video::Screen &screen, const machine::WidePage &page, uint16_t *pixels)
{
    for (unsigned i = 0; i < page.bar_count; ++i) {
        const auto &bar = page.bars[i];
        const int first = std::max(0, bar.x);
        const int last = std::min(video::kScreenW, bar.x + bar.width);
        if (first >= last) continue;
        const int left = first * video::kWideW / video::kScreenW;
        const int right = last * video::kWideW / video::kScreenW;
        for (int y = std::max(0, bar.y); y < std::min(video::kScreenH, bar.y + bar.height); ++y) {
            const auto *original = screen.bitmap.px + (screen.start_row + y) * screen.bitmap.w + video::kScreenX;
            auto *row = pixels + static_cast<size_t>(y) * video::kWideW;
            for (int x = left; x < right; ++x)
                row[x] = original[first + (x - left) * (last - first) / (right - left)];
        }
    }
}

template <class Draw>
void render_wide_picture(const video::Screen &screen, const machine::ImageRom &images, machine::WidePage page,
                         const std::vector<machine::WideCommand> &background,
                         const std::vector<machine::WideCommand> &objects, const std::vector<uint16_t> &before_bars,
                         uint16_t *pixels, uint32_t *argb, Draw draw)
{
    std::fill_n(pixels, video::kWideW * video::kWideH, uint16_t{0});
    const video::Surface surface{pixels, video::kWideW, video::kWideH};
    const video::Window window{0, 0, video::kWideW - 1, video::kWideH - 1};
    const auto blit = [&](const auto &words, int x) {
        draw(words.data(), surface, window, x, -screen.start_row);
    };
    constexpr auto stretch = (video::kScale1x * video::kScreenW + video::kWideW / 2) / video::kWideW;

    if (page.game_state == eq::game::INSELECT) {
        draw_wide_select_background(background, images, blit);
    } else {
        for (const auto &entry : background) blit(entry.command.words(), video::kWideX);
        // Extend a flat screen's scenery when the stage itself does not reach the side columns.
        int left = 0, right = 0;
        for (int y = 0; y < video::kWideH; ++y) {
            const auto *row = pixels + static_cast<size_t>(y) * video::kWideW;
            left += std::count_if(row, row + video::kWideLeft, [](uint16_t p) { return p != 0; });
            right += std::count_if(row + video::kWideLeft + video::kScreenW, row + video::kWideW, [](uint16_t p) { return p != 0; });
        }
        if (left < video::kWideLeft * video::kWideH / 4 || right < video::kWideLeft * video::kWideH / 4) {
            std::fill_n(pixels, video::kWideW * video::kWideH, uint16_t{0});
            for (const auto &entry : background) {
                auto words = entry.command.words();
                const int x = static_cast<int16_t>(words[4]) - video::kScreenX;
                words[4] = static_cast<uint16_t>(video::scaled_size(x, stretch));
                words[10] = stretch;
                blit(words, 0);
            }
        }
    }

    const bool match = page.game_state == eq::game::INGAME && !page.use_native_picture;
    const bool ladder = page.game_state == eq::game::INPREGAME2;
    if (match || ladder) {
        for (const auto &entry : objects) {
            // The ladder shares the ring backdrop with its world sprites. Its titles and portraits are UI.
            if (ladder && (entry.panel || (entry.flags & eq::display::M_SCRNREL))) continue;
            auto words = entry.command.words();
            const int x = static_cast<int16_t>(words[4]);
            const int y = static_cast<int16_t>(words[5]) - screen.start_row;
            const int width = static_cast<int16_t>(words[6]);
            const int height = static_cast<int16_t>(words[7]);
            video::Window clipped = window;
            if (ladder) {
                clipped.t = std::max(0, page.top);
                clipped.b = std::min(video::kWideH, page.bottom) - 1;
                if (clipped.t > clipped.b) continue;
            }
            if (entry.panel) {
                // Only a solid full-width fill extends to both edges. Image plates follow their submitted position.
                const bool full_width = x <= video::kScreenX && x + width >= video::kScreenX + video::kScreenW;
                if (full_width && !images.find(entry.command.get(DrawCommand::source))) {
                    words[4] = static_cast<uint16_t>(-video::kWideX);
                    words[10] = stretch;
                } else {
                    clipped.l = video::kWideLeft;
                    clipped.r = video::kWideLeft + video::kScreenW - 1;
                }
            } else if (entry.object_id == eq::game::TYPE_MESS1) {
                words[4] = static_cast<uint16_t>(x - video::kWideLeft);
            } else if (entry.object_id == eq::game::TYPE_MESS2) {
                words[4] = static_cast<uint16_t>(x + video::kWideW - video::kScreenW - video::kWideLeft);
            } else if (entry.flags & eq::display::M_SCRNREL) {
                // The corner meters share the top band. Banners and announcements retain the game's animation path.
                if (y >= 0 && y + height <= 60) {
                    const int centre = x - video::kScreenX + width / 2;
                    if (centre < video::kScreenW / 2 - 30) words[4] = static_cast<uint16_t>(x - video::kWideLeft);
                    else if (centre > video::kScreenW / 2 + 30) words[4] = static_cast<uint16_t>(x + video::kWideLeft);
                } else {
                    clipped.l = video::kWideLeft;
                    clipped.r = video::kWideLeft + video::kScreenW - 1;
                }
            }
            draw(words.data(), surface, clipped, video::kWideX, -screen.start_row);
        }
    }
    // The select wall covers the two-pixel left gutter of the board's visible area.
    // The UI beside that gutter keeps its original positions and pixel size.
    const int gutter = page.game_state == eq::game::INSELECT ? 2 : 0;
    if (page.bar_count && !before_bars.empty()) {
        for (int y = 0; y < video::kScreenH; ++y)
            std::copy_n(before_bars.data() + y * video::kScreenW + gutter, video::kScreenW - gutter,
                        pixels + y * video::kWideW + video::kWideLeft + gutter);
        draw_wide_bars(screen, page, pixels);
        video::wide_to_argb(pixels, screen.colors, argb);
    } else {
        video::wide_to_argb(pixels, screen.colors, argb);
        if (!match) screen.to_argb(argb + video::kWideLeft, video::kWideW, gutter);
    }
}

}  // namespace wwf::game
