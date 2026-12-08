#include "renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace wwf {

namespace {
constexpr int kScanSteps = 8;  // the scanline mask's rows per game row (smoothed between them by the GPU)
constexpr double kScanDark = 0.45;  // the darkest a scanline gets (alpha)
}  // namespace

Renderer::~Renderer()
{
    if (scan_) SDL_DestroyTexture(scan_);
    if (pre_) SDL_DestroyTexture(pre_);
    if (tex_) SDL_DestroyTexture(tex_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
}

bool Renderer::open(const char *title, int game_w, int game_h, int win_w, int win_h, std::string &error,
                    const std::string &settings)
{
    gw_ = game_w;
    gh_ = game_h;
    settings_ = settings;
    load_settings();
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
    targets_ = SDL_RenderTargetSupported(ren_) == SDL_TRUE;
    tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, gw_, gh_);
    if (!tex_) {
        error = std::string("texture: ") + SDL_GetError();
        return false;
    }
    if (fullscreen_at_start_) SDL_SetWindowFullscreen(win_, SDL_WINDOW_FULLSCREEN_DESKTOP);
    return true;
}

// The picture's place in the output: as large as fits with the chosen aspect, centered; Pixel: a whole-number
// vertical scale.
SDL_Rect Renderer::picture_rect() const
{
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(ren_, &ow, &oh);
    const double aspect = square_pixels_ ? static_cast<double>(gw_) / gh_ : 4.0 / 3.0;
    int h = std::min(oh, static_cast<int>(std::floor(ow / aspect)));
    if (filter_ == ScaleFilter::Pixel && h >= gh_) h = h / gh_ * gh_;
    int w = static_cast<int>(std::lround(h * aspect));
    if (square_pixels_ && filter_ == ScaleFilter::Pixel) w = h / gh_ * gw_;
    w = std::min(w, ow);
    return SDL_Rect{(ow - w) / 2, (oh - h) / 2, w, h};
}

bool Renderer::to_game(int win_x, int win_y, int &game_x, int &game_y) const
{
    int ww = 0, wh = 0, ow = 0, oh = 0;
    SDL_GetWindowSize(win_, &ww, &wh);
    SDL_GetRendererOutputSize(ren_, &ow, &oh);
    if (ww <= 0 || wh <= 0) return false;
    const double x = static_cast<double>(win_x) * ow / ww, y = static_cast<double>(win_y) * oh / wh;  // high DPI
    const SDL_Rect r = picture_rect();
    if (r.w <= 0 || r.h <= 0) return false;
    game_x = static_cast<int>(std::floor((x - r.x) * gw_ / r.w));
    game_y = static_cast<int>(std::floor((y - r.y) * gh_ / r.h));
    return game_x >= 0 && game_x < gw_ && game_y >= 0 && game_y < gh_;
}

bool Renderer::ensure_prescaled(int w, int h)
{
    if (pre_ && pre_w_ == w && pre_h_ == h) return true;
    if (pre_) SDL_DestroyTexture(pre_);
    pre_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    pre_w_ = w;
    pre_h_ = h;
    if (!pre_) return false;
    SDL_SetTextureScaleMode(pre_, SDL_ScaleModeLinear);
    return true;
}

// One column, kScanSteps rows per game row: clear in the row's middle, darkening to its lower edge and the next
// row's top. Stretched over the picture with smoothing it follows the rows at any scale.
bool Renderer::ensure_scanlines()
{
    if (scan_) return true;
    const int n = gh_ * kScanSteps;
    scan_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, n);
    if (!scan_) return false;
    std::vector<uint32_t> px(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const double t = (i % kScanSteps + 0.5) / kScanSteps;   // 0..1 within the row
        const double edge = std::pow(std::cos(3.14159265358979 * t) , 2.0);  // 1 at the row's edges, 0 in its middle
        const auto a = static_cast<uint32_t>(std::lround(255.0 * kScanDark * edge));
        px[static_cast<size_t>(i)] = a << 24;  // black, alpha a
    }
    SDL_UpdateTexture(scan_, nullptr, px.data(), static_cast<int>(sizeof(uint32_t)));
    SDL_SetTextureBlendMode(scan_, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(scan_, SDL_ScaleModeLinear);
    return true;
}

void Renderer::start_screen_change(const uint32_t *outgoing, const std::vector<uint32_t> &art)
{
    if (art.empty()) return;
    const auto *frame = curtain_.active() && !composed_.empty() ? composed_.data() : outgoing;
    outgoing_.assign(frame, frame + gw_ * gh_);
    door_art_ = art; // the outgoing session and its menu can now be destroyed
    composed_ = outgoing_;
    curtain_.start();
    cues_.push_back(StoneTransition::whoosh);
    next_tick_ = SDL_GetPerformanceCounter();
}

void Renderer::reveal_from_stone(const std::vector<uint32_t> &art)
{
    door_art_ = art;
    composed_ = art;
    curtain_.start_closed();
    next_tick_ = 0;
}

bool Renderer::cover_for_handoff(const uint32_t *outgoing, const std::vector<uint32_t> &art,
                                 const std::function<void()> &pump_audio)
{
    start_screen_change(outgoing, art);
    while (curtain_.active() && !curtain_.covered()) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) if (event.type == SDL_QUIT) return false;
        present(outgoing, false);
        pump_audio();
        SDL_Delay(1);
    }
    next_tick_ = 0; // restart the UI clock after constructing the next session
    return true;
}

void Renderer::present(const uint32_t *argb, bool ready)
{
    if (curtain_.active()) {
        const Uint64 now = SDL_GetPerformanceCounter();
        const Uint64 tick = static_cast<Uint64>(SDL_GetPerformanceFrequency() / kArcadeHz);
        if (!next_tick_) next_tick_ = now + tick;
        while (now >= next_tick_ && curtain_.active()) {
            next_tick_ += tick;
            const auto event = curtain_.advance(ready);
            if (event == StoneTransition::Event::impact) cues_.push_back(StoneTransition::crash);
            if (event == StoneTransition::Event::opening) cues_.push_back(StoneTransition::whoosh);
            if (curtain_.covered()) {
                next_tick_ = now + tick;
                break;
            }
        }
        if (curtain_.active()) {
            const auto *base = curtain_.closing() ? outgoing_.data() : argb;
            composed_.assign(base, base + gw_ * gh_);
            curtain_.draw(composed_.data(), door_art_.data(), {0, 0, gw_, gh_});
            argb = composed_.data();
        }
    }
    SDL_UpdateTexture(tex_, nullptr, argb, gw_ * static_cast<int>(sizeof(uint32_t)));
    const SDL_Rect dst = picture_rect();
    SDL_SetRenderTarget(ren_, nullptr);
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    if (filter_ == ScaleFilter::Smooth) {
        SDL_SetTextureScaleMode(tex_, SDL_ScaleModeLinear);
        SDL_RenderCopy(ren_, tex_, nullptr, &dst);
    } else {
        // sharp bilinear: whole-number enlargement with nearest pixels, then smoothly the rest of the way
        SDL_SetTextureScaleMode(tex_, SDL_ScaleModeNearest);
        const int kx = std::max(1, dst.w / gw_), ky = std::max(1, dst.h / gh_);
        const bool exact = dst.w == gw_ * kx && dst.h == gh_ * ky;
        if (exact || !targets_ || !ensure_prescaled(gw_ * kx, gh_ * ky)) {
            SDL_RenderCopy(ren_, tex_, nullptr, &dst);
        } else {
            SDL_SetRenderTarget(ren_, pre_);
            SDL_RenderCopy(ren_, tex_, nullptr, nullptr);
            SDL_SetRenderTarget(ren_, nullptr);
            SDL_RenderCopy(ren_, pre_, nullptr, &dst);
        }
    }
    if (scanlines_ && ensure_scanlines()) SDL_RenderCopy(ren_, scan_, nullptr, &dst);
    SDL_RenderPresent(ren_);
}

void Renderer::toggle_fullscreen()
{
    const bool fs = (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    SDL_SetWindowFullscreen(win_, fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    save_settings();
}

void Renderer::toggle_aspect()
{
    square_pixels_ = !square_pixels_;
    save_settings();
}

void Renderer::cycle_filter()
{
    filter_ = filter_ == ScaleFilter::Sharp ? ScaleFilter::Pixel
            : filter_ == ScaleFilter::Pixel ? ScaleFilter::Smooth
                                            : ScaleFilter::Sharp;
    save_settings();
}

void Renderer::toggle_scanlines()
{
    scanlines_ = !scanlines_;
    save_settings();
}

void Renderer::set_filter(ScaleFilter f)
{
    filter_ = f;
    save_settings();
}

void Renderer::set_square_pixels(bool on)
{
    square_pixels_ = on;
    save_settings();
}

void Renderer::set_scanlines(bool on)
{
    scanlines_ = on;
    save_settings();
}

bool Renderer::fullscreen() const
{
    return win_ && (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
}

void Renderer::set_fullscreen(bool on)
{
    if (win_ && on != fullscreen()) toggle_fullscreen();
}

// The settings file: "key value" lines (fullscreen 0/1, filter sharp/pixel/smooth, aspect 4:3/square, scanlines 0/1).
void Renderer::load_settings()
{
    if (settings_.empty()) return;
    std::FILE *f = std::fopen(settings_.c_str(), "r");
    if (!f) return;
    char key[32], value[32];
    while (std::fscanf(f, "%31s %31s", key, value) == 2) {
        const std::string k = key, v = value;
        if (k == "fullscreen") fullscreen_at_start_ = v == "1";
        else if (k == "filter") filter_ = v == "pixel" ? ScaleFilter::Pixel : v == "smooth" ? ScaleFilter::Smooth : ScaleFilter::Sharp;
        else if (k == "aspect") square_pixels_ = v == "square";
        else if (k == "scanlines") scanlines_ = v == "1";
    }
    std::fclose(f);
}

void Renderer::save_settings() const
{
    if (settings_.empty() || !win_) return;
    std::FILE *f = std::fopen(settings_.c_str(), "w");
    if (!f) return;
    const bool fs = (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    std::fprintf(f, "fullscreen %d\nfilter %s\naspect %s\nscanlines %d\n", fs ? 1 : 0,
                 filter_ == ScaleFilter::Pixel ? "pixel" : filter_ == ScaleFilter::Smooth ? "smooth" : "sharp",
                 square_pixels_ ? "square" : "4:3", scanlines_ ? 1 : 0);
    std::fclose(f);
}

}  // namespace wwf
