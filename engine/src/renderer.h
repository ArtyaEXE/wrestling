// GPU presentation: the game picture is uploaded once per shown frame at its native size and the graphics card
// scales it to the window (aspect kept, letterboxed). No CPU upscaling.
#pragma once
#include <SDL.h>

#include <cstdint>
#include <string>

namespace wwf {

enum class ScaleFilter { Sharp, Smooth };

class Renderer {
public:
    ~Renderer();
    bool open(const char *title, int game_w, int game_h, int win_w, int win_h, std::string &error);
    void present(const uint32_t *argb);
    void toggle_fullscreen();
    void cycle_filter();
    void toggle_aspect();  // 4:3 cabinet monitor <-> square pixels
    const char *renderer_name() const { return info_name_.c_str(); }

private:
    void make_texture();
    SDL_Window *win_ = nullptr;
    SDL_Renderer *ren_ = nullptr;
    SDL_Texture *tex_ = nullptr;
    int gw_ = 0, gh_ = 0;
    ScaleFilter filter_ = ScaleFilter::Sharp;
    bool square_pixels_ = false;
    void apply_aspect();
    std::string info_name_;
};

}  // namespace wwf
