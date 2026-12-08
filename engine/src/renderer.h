// GPU presentation: the game picture is uploaded once per shown frame at its native size (400x254) and the graphics
// card scales it to the window, aspect kept, letterboxed. No CPU upscaling.
//
// Scaling (F10 cycles):
//  - Sharp: "sharp bilinear" (as emulators do): the picture is first enlarged by whole numbers with nearest pixels,
//    then smoothly to the window. Every game pixel the same size and crisp, no uneven rows, almost no blur.
//  - Pixel: whole-number vertical scale only (pixel perfect rows), black bars around; horizontal as Sharp.
//  - Smooth: plain bilinear.
// Aspect (F9): the cabinet's 4:3 monitor (non-square pixels, as on the arcade) or square pixels.
// Scanlines (F5): dark lines between the game's rows, like the cabinet's CRT, at any scale.
// The choices and full screen (F11) are kept in a settings file between runs.
#pragma once
#include <SDL.h>
#include <functional>
#include "stone_transition.h"

#include <cstdint>
#include <string>
#include <vector>

namespace wwf {

enum class ScaleFilter { Sharp, Pixel, Smooth };

class Renderer {
public:
    ~Renderer();
    bool is_open() const { return win_ != nullptr; }
    // settings: a file the display choices are read from and saved to ("" = none)
    bool open(const char *title, int game_w, int game_h, int win_w, int win_h, std::string &error,
              const std::string &settings = "");
    void present(const uint32_t *argb, bool ready = true);
    // the stone doors between screens (stone_transition.h)
    void start_screen_change(const uint32_t *outgoing, const std::vector<uint32_t> &art);
    bool cover_for_handoff(const uint32_t *outgoing, const std::vector<uint32_t> &art,
                           const std::function<void()> &pump_audio);
    std::vector<int> take_transition_sounds() { std::vector<int> result; result.swap(cues_); return result; }
    bool changing_screen() const { return curtain_.active(); }
    void reveal_from_stone(const std::vector<uint32_t> &art);
    void toggle_fullscreen();
    void cycle_filter();
    void toggle_aspect();  // 4:3 cabinet monitor <-> square pixels
    void toggle_scanlines();
    // the same choices one by one (the settings menu's Display page); each is saved like the keys' toggles
    ScaleFilter filter() const { return filter_; }
    void set_filter(ScaleFilter f);
    bool square_pixels() const { return square_pixels_; }
    void set_square_pixels(bool on);
    bool scanlines() const { return scanlines_; }
    void set_scanlines(bool on);
    bool fullscreen() const;
    void set_fullscreen(bool on);
    // A window position (mouse events) in game pixels; false outside the picture.
    bool to_game(int win_x, int win_y, int &game_x, int &game_y) const;
    const char *renderer_name() const { return info_name_.c_str(); }
    SDL_Window *window() const { return win_; }  // the dev status title

private:
    SDL_Rect picture_rect() const;  // where the picture goes in the output (renderer pixels)
    void load_settings();
    void save_settings() const;
    bool ensure_prescaled(int w, int h);
    bool ensure_scanlines();
    StoneTransition curtain_;
    std::vector<int> cues_;
    std::vector<uint32_t> outgoing_, composed_, door_art_;
    Uint64 next_tick_ = 0;
    SDL_Window *win_ = nullptr;
    SDL_Renderer *ren_ = nullptr;
    SDL_Texture *tex_ = nullptr;        // the game picture, native size
    SDL_Texture *pre_ = nullptr;        // Sharp / Pixel: the picture enlarged by whole numbers
    SDL_Texture *scan_ = nullptr;       // the scanline mask, one column
    int pre_w_ = 0, pre_h_ = 0;
    int gw_ = 0, gh_ = 0;
    ScaleFilter filter_ = ScaleFilter::Sharp;
    bool square_pixels_ = false;
    bool scanlines_ = false;
    bool fullscreen_at_start_ = false;  // from the settings file
    bool targets_ = false;             // render targets supported (else Sharp falls back to nearest)
    std::string settings_;
    std::string info_name_;
};

}  // namespace wwf
