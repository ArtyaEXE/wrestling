#pragma once

#include "machine/images.h"
#include "machine/machine.h"
#include "video/screen.h"

#include <algorithm>
#include <limits>
#include <string_view>
#include <vector>

namespace wwf::game {

inline bool is_select_wall_piece(const DrawCommand &command, const machine::ImageRom &images)
{
    const auto *image = images.find(command.get(DrawCommand::source));
    if (!image) return false;
    const std::string_view name = image->name;
    // WWFSELBK also contains the panels, nameplates and grid tiles. These six pieces are the wall itself.
    return name == "WWFSELBK_2" || name == "WWFSELBK_3" || name == "WWFSELBK_4" ||
           name == "WWFSELBK_10" || name == "WWFSELBK_11" || name == "WWFSELBK_12";
}

template <class Draw>
void draw_wide_select_background(const std::vector<machine::WideCommand> &background, const machine::ImageRom &images,
                                 Draw draw)
{
    int wall_left = std::numeric_limits<int>::max();
    for (const auto &entry : background)
        if (is_select_wall_piece(entry.command, images))
            wall_left = std::min(wall_left,
                                 static_cast<int>(static_cast<int16_t>(entry.command.get(DrawCommand::position))));

    // The 400-pixel stone wall covers the wide picture. Every other background piece keeps the same
    // coordinates as the foreground in the centered classic area.
    constexpr auto stretch = (video::kScale1x * video::kScreenW + video::kWideW / 2) / video::kWideW;
    for (const auto &entry : background) {
        auto words = entry.command.words();
        if (is_select_wall_piece(entry.command, images)) {
            const int local_x = static_cast<int16_t>(words[4]) - wall_left;
            words[4] = static_cast<uint16_t>(video::scaled_size(local_x, stretch));
            words[10] = stretch;
            draw(words, 0);
        } else {
            draw(words, video::kWideX);
        }
    }
}

}  // namespace wwf::game
