#include "renderer.h"

namespace wwf {

Renderer::~Renderer()
{
    if (tex_) SDL_DestroyTexture(tex_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
}

bool Renderer::open(const char *title, int game_w, int game_h, int win_w, int win_h, std::string &error)
{
    gw_ = game_w;
    gh_ = game_h;
    win_ = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win_) {
        error = std::string("window: ") + SDL_GetError();
        return false;
    }
    ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren_) {
        error = std::string("GPU renderer: ") + SDL_GetError();
        return false;
    }
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(ren_, &info) == 0) info_name_ = info.name;
    // The arcade monitor is 4:3; the 400x254 picture is stretched to it (non-square pixels, as on the cabinet).
    apply_aspect();
    make_texture();
    return tex_ != nullptr;
}

void Renderer::make_texture()
{
    if (tex_) SDL_DestroyTexture(tex_);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, filter_ == ScaleFilter::Sharp ? "0" : "1");
    tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, gw_, gh_);
}

void Renderer::present(const uint32_t *argb)
{
    SDL_UpdateTexture(tex_, nullptr, argb, gw_ * static_cast<int>(sizeof(uint32_t)));
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    SDL_RenderCopy(ren_, tex_, nullptr, nullptr);
    SDL_RenderPresent(ren_);
}

void Renderer::toggle_fullscreen()
{
    const bool fs = (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    SDL_SetWindowFullscreen(win_, fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

void Renderer::apply_aspect()
{
    if (square_pixels_)
        SDL_RenderSetLogicalSize(ren_, gw_, gh_);
    else
        SDL_RenderSetLogicalSize(ren_, gh_ * 4 / 3, gh_);
}

void Renderer::toggle_aspect()
{
    square_pixels_ = !square_pixels_;
    apply_aspect();
}

void Renderer::cycle_filter()
{
    filter_ = filter_ == ScaleFilter::Sharp ? ScaleFilter::Smooth : ScaleFilter::Sharp;
    make_texture();
}

}  // namespace wwf
