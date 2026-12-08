// Where the picture goes in the output: one place for the window's presentation and for the headless composition
// check (--picture-rect), so the geometry the player sees is the geometry that can be checked without a monitor.
#pragma once
#include <algorithm>
#include <cmath>

namespace wwf {

struct PicturePlacement {
    int x = 0, y = 0, width = 0, height = 0;
};

// The classic picture's aspect: the cabinet's 4:3 monitor (non-square pixels) or square pixels.
inline double classic_aspect(bool square_pixels, int classic_w, int classic_h)
{
    return square_pixels ? static_cast<double>(classic_w) / classic_h : 4.0 / 3.0;
}

// The picture's place in an out_w x out_h output: as large as fits, centered.
//  - The classic picture keeps the player's choices: 4:3 or square pixels, and with the Pixel filter a whole-number
//    vertical scale (so it can leave bars, as before).
//  - The wide picture is presented as 16:9 at the picture's own size and always fills as much of the output as a
//    16:9 picture can: the square-pixel choice and the Pixel filter's whole-number step do not apply to it (they
//    would change its proportions or leave bars on a 16:9 output). Its 533 columns are a rounded 533.3, so the
//    placement uses the exact 16:9 ratio and a 1280x720, 1920x1080 or 2560x1440 output is filled exactly.
inline PicturePlacement picture_placement(int out_w, int out_h, int pic_w, int pic_h, int classic_w, int classic_h,
                                          bool square_pixels, bool whole_number)
{
    PicturePlacement p;
    if (out_w <= 0 || out_h <= 0 || pic_w <= 0 || pic_h <= 0 || classic_w <= 0 || classic_h <= 0) return p;
    if (pic_w > classic_w) {
        const double scale = std::min(out_w / 16.0, out_h / 9.0);
        p.width = std::min(out_w, static_cast<int>(std::lround(scale * 16.0)));
        p.height = std::min(out_h, static_cast<int>(std::lround(scale * 9.0)));
    } else {
        const double aspect = classic_aspect(square_pixels, classic_w, classic_h);
        int h = std::min(out_h, static_cast<int>(std::floor(out_w / aspect)));
        if (whole_number && h >= pic_h) h = h / pic_h * pic_h;
        int w = static_cast<int>(std::lround(h * aspect));
        if (square_pixels && whole_number) w = h / pic_h * pic_w;
        p.width = std::min(w, out_w);
        p.height = h;
    }
    p.x = (out_w - p.width) / 2;
    p.y = (out_h - p.height) / 2;
    return p;
}

}  // namespace wwf
