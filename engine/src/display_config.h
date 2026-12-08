// The display modes and their settings: the output window/monitor, the confirmed and trial configurations,
// and the display.txt persistence. The game frame keeps its own size (see present); only the output changes.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace wwf {

enum class WindowMode { Windowed, Borderless, Fullscreen };
enum class ScaleFilter { Sharp, Pixel, Smooth };

// What the game presents: the classic 4:3 picture (video/screen.h kScreenW x kScreenH), or the wide 16:9 one (the
// arena drawn past the classic frame's edges, the classic picture centered in it).
enum class FrameView { Classic, Wide };

struct DisplayModeInfo {
    int width = 0, height = 0, refresh = 0;
};

// The window's place and the fullscreen mode. The window position/size are kept across mode changes.
struct DisplayConfig {
    WindowMode mode = WindowMode::Windowed;
    WindowMode last_fullscreen = WindowMode::Borderless;
    int monitor = 0;
    int window_width = 1280, window_height = 720;
    int window_x = -1, window_y = -1;  // -1: centered on the monitor
    int fullscreen_width = 0, fullscreen_height = 0, fullscreen_refresh = 0;
    FrameView frame_view = FrameView::Classic;
    ScaleFilter filter = ScaleFilter::Sharp;
    bool square_pixels = false;
    bool scanlines = false;

    bool same_output(const DisplayConfig &other) const
    {
        if (mode != other.mode || monitor != other.monitor) return false;
        if (mode == WindowMode::Windowed)
            return window_width == other.window_width && window_height == other.window_height;
        if (mode == WindowMode::Fullscreen)
            return fullscreen_width == other.fullscreen_width && fullscreen_height == other.fullscreen_height &&
                   fullscreen_refresh == other.fullscreen_refresh;
        return true;
    }

    bool same_picture(const DisplayConfig &other) const
    {
        return frame_view == other.frame_view && filter == other.filter &&
               square_pixels == other.square_pixels && scanlines == other.scanlines;
    }
};

}  // namespace wwf
