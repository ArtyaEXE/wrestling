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
#include "display_config.h"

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
              const std::string &settings = "", bool safe_video = false);
    // Present a picture of w x h (the classic frame or the wide one): native size uploaded, the graphics card scales
    // it to the output with the aspect from w and the classic pixel size.
    void present(const uint32_t *argb, int width, int height, bool ready = true);
    // The picture the game draws: the classic 4:3 frame or the wide 16:9 one.
    FrameView frame_view() const { return frame_view_; }
    void set_frame_view(FrameView view);
    // Whether the picture on screen now is the wide one (the mouse's game coordinates come from it).
    bool presented_wide() const { return pic_w_ > gw_; }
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

    // The output's displays and their modes (SDL2). display_modes: the fullscreen modes, largest first.
    static int display_count();
    static std::string display_name(int monitor);
    static std::vector<DisplayModeInfo> display_modes(int monitor);
    // The window sizes that fit the monitor's usable area: 1280x720, 1600x900, 1920x1080, ... and the current.
    static std::vector<std::pair<int, int>> window_sizes(int monitor);
    // The confirmed display configuration; apply_display makes a trial of a new one (the previous is kept),
    // keep_display saves it, revert_display restores the previous. The caller owns the 15 s timer.
    const DisplayConfig &display() const { return display_; }
    const DisplayConfig &trial_display() const { return trial_; }
    bool display_pending() const { return pending_; }
    bool apply_display(const DisplayConfig &config, std::string &error);
    void keep_display();
    void poll_display_trial();  // the window loop: revert when the 15 s run out (any focus, any pause)
    uint64_t display_deadline() const { return trial_deadline_; }
    void revert_display();
    // F11: Windowed <-> the last fullscreen mode; applies and saves at once (no trial screen in the game).
    void set_window_mode(WindowMode mode);
    WindowMode window_mode() const;
    // A window position (mouse events) in game pixels; false outside the picture.
    bool to_game(int win_x, int win_y, int &game_x, int &game_y) const;
    const char *renderer_name() const { return info_name_.c_str(); }
    SDL_Window *window() const { return win_; }  // the dev status title

private:
    SDL_Rect picture_rect() const;  // where the picture goes in the output (renderer pixels)
    bool ensure_picture(int w, int h);  // the texture at the picture's native size
    void load_settings();
    void save_settings();
    bool apply_output(const DisplayConfig &config, std::string &error);  // the SDL calls + verification
    void default_display();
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
    int gw_ = 0, gh_ = 0;            // the classic picture's size (the window is sized for it)
    int pic_w_ = 0, pic_h_ = 0;      // the picture presented now: gw_ x gh_ or the wide one
    FrameView frame_view_ = FrameView::Classic;
    ScaleFilter filter_ = ScaleFilter::Sharp;
    bool square_pixels_ = false;
    bool scanlines_ = false;
    DisplayConfig display_, trial_, previous_;
    bool pending_ = false;
    uint64_t trial_deadline_ = 0;
    bool safe_video_ = false;  // --safe-video: a visible window with the defaults, the file untouched
    bool targets_ = false;             // render targets supported (else Sharp falls back to nearest)
    std::string settings_;
    std::string info_name_;
};

}  // namespace wwf
