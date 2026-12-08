#include "renderer.h"

#include "picture_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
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
                    const std::string &settings, bool safe_video)
{
    gw_ = game_w;
    gh_ = game_h;
    settings_ = settings;
    safe_video_ = safe_video;
    if (!safe_video_) load_settings();
    const int open_w = std::clamp(display_.window_width, 320, 3840);
    const int open_h = std::clamp(display_.window_height, 240, 2160);
    const int open_x = display_.window_x < 0 ? SDL_WINDOWPOS_CENTERED : display_.window_x;
    const int open_y = display_.window_y < 0 ? SDL_WINDOWPOS_CENTERED : display_.window_y;
    win_ = SDL_CreateWindow(title, open_x, open_y, open_w, open_h,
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
    pic_w_ = gw_;
    pic_h_ = gh_;
    if (!safe_video_ && display_.mode != WindowMode::Windowed) {
        std::string ignored;
        apply_output(display_, ignored);  // a mode the current displays no longer offer falls back to the window
        if (window_mode() == WindowMode::Windowed) display_.mode = WindowMode::Windowed;
    }
    return true;
}

// The picture's place in the output (picture_layout.h): the classic 4:3 frame keeps the player's aspect and
// whole-number choices; the wide 16:9 picture always fills as much of the output as a 16:9 picture can, so the
// square-pixel and Pixel choices leave the wide picture's proportions and size alone.
SDL_Rect Renderer::picture_rect() const
{
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(ren_, &ow, &oh);
    const PicturePlacement p =
        picture_placement(ow, oh, pic_w_ > 0 ? pic_w_ : gw_, pic_h_ > 0 ? pic_h_ : gh_, gw_, gh_, square_pixels_,
                          filter_ == ScaleFilter::Pixel);
    return SDL_Rect{p.x, p.y, p.width, p.height};
}

bool Renderer::ensure_picture(int w, int h)
{
    if (!ren_ || w <= 0 || h <= 0) return false;
    if (tex_ && pic_w_ == w && pic_h_ == h) return true;
    if (tex_) SDL_DestroyTexture(tex_);
    tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    pic_w_ = w;
    pic_h_ = h;
    return tex_ != nullptr;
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
    game_x = static_cast<int>(std::floor((x - r.x) * (pic_w_ > 0 ? pic_w_ : gw_) / r.w));
    game_y = static_cast<int>(std::floor((y - r.y) * (pic_h_ > 0 ? pic_h_ : gh_) / r.h));
    return game_x >= 0 && game_x < (pic_w_ > 0 ? pic_w_ : gw_) && game_y >= 0 && game_y < (pic_h_ > 0 ? pic_h_ : gh_);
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
    const int w = pic_w_ > 0 ? pic_w_ : gw_, h = pic_h_ > 0 ? pic_h_ : gh_;
    const size_t n = static_cast<size_t>(w) * h;
    const auto *frame = curtain_.active() && composed_.size() == n ? composed_.data() : outgoing;
    outgoing_.assign(frame, frame + n);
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
    const int w = pic_w_ > 0 ? pic_w_ : gw_, h = pic_h_ > 0 ? pic_h_ : gh_;
    while (curtain_.active() && !curtain_.covered()) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) if (event.type == SDL_QUIT) return false;
        present(outgoing, w, h, false);
        pump_audio();
        SDL_Delay(1);
    }
    next_tick_ = 0; // restart the UI clock after constructing the next session
    return true;
}

void Renderer::present(const uint32_t *argb, int width, int height, bool ready)
{
    if (!ensure_picture(width, height)) return;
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
            // The doors are drawn on the picture being presented (the classic canvas or the wide one): on the wide
            // canvas the stone art is stretched across it, so the halves reach the wide edges.
            const size_t n = static_cast<size_t>(width) * height;
            const auto *base = curtain_.closing() && outgoing_.size() == n ? outgoing_.data() : argb;
            composed_.assign(base, base + n);
            curtain_.draw(composed_.data(), door_art_.data(), width, StoneTransition::Rect{0, 0, kScreenW, kScreenH});
            argb = composed_.data();
        }
    }
    SDL_UpdateTexture(tex_, nullptr, argb, width * static_cast<int>(sizeof(uint32_t)));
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
        const int kx = std::max(1, dst.w / width), ky = std::max(1, dst.h / height);
        const bool exact = dst.w == width * kx && dst.h == height * ky;
        if (exact || !targets_ || !ensure_prescaled(width * kx, height * ky)) {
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
    set_window_mode(fullscreen() ? WindowMode::Windowed
                                 : (display_.mode == WindowMode::Fullscreen ? WindowMode::Fullscreen
                                                                            : WindowMode::Borderless));
}

void Renderer::toggle_aspect()
{
    square_pixels_ = !square_pixels_;
    save_settings();
}

void Renderer::set_frame_view(FrameView view)
{
    if (view == frame_view_) return;
    frame_view_ = view;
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
    return win_ && (SDL_GetWindowFlags(win_) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
}

void Renderer::set_fullscreen(bool on)
{
    if (!win_) return;
    if (!on) {
        if (fullscreen()) set_window_mode(WindowMode::Windowed);
        return;
    }
    set_window_mode(display_.mode == WindowMode::Fullscreen ? WindowMode::Fullscreen : WindowMode::Borderless);
}

WindowMode Renderer::window_mode() const
{
    if (!win_) return display_.mode;
    const Uint32 flags = SDL_GetWindowFlags(win_);
    if (flags & SDL_WINDOW_FULLSCREEN) return WindowMode::Fullscreen;
    if (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) return WindowMode::Borderless;
    return WindowMode::Windowed;
}

int Renderer::display_count() { return SDL_GetNumVideoDisplays(); }

std::string Renderer::display_name(int monitor)
{
    const char *name = SDL_GetDisplayName(monitor);
    return name ? std::string(name) : "Display " + std::to_string(monitor + 1);
}

std::vector<DisplayModeInfo> Renderer::display_modes(int monitor)
{
    std::vector<DisplayModeInfo> modes;
    const int count = SDL_GetNumDisplayModes(monitor);
    for (int i = 0; i < count; ++i) {
        SDL_DisplayMode mode{};
        if (SDL_GetDisplayMode(monitor, i, &mode) != 0) continue;
        modes.push_back({mode.w, mode.h, mode.refresh_rate});
    }
    std::sort(modes.begin(), modes.end(), [](const DisplayModeInfo &a, const DisplayModeInfo &b) {
        return a.width * a.height > b.width * b.height ||
               (a.width * a.height == b.width * b.height && a.refresh > b.refresh);
    });
    return modes;
}

std::vector<std::pair<int, int>> Renderer::window_sizes(int monitor)
{
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(monitor, &usable) != 0) usable = {0, 0, 1920, 1080};
    std::vector<std::pair<int, int>> result;
    for (const auto &size : {std::pair{1280, 720}, std::pair{1600, 900}, std::pair{1920, 1080},
                             std::pair{2560, 1440}, std::pair{3840, 2160}})
        if (size.first <= usable.w && size.second <= usable.h) result.push_back(size);
    if (result.empty())
        result.push_back({std::max(320, usable.w * 2 / 3), std::max(240, usable.h * 2 / 3)});
    return result;
}

// The SDL calls: leave the current mode, enter the new one, verify what the window and its output became.
bool Renderer::apply_output(const DisplayConfig &config, std::string &error)
{
    if (!win_) return false;
    const DisplayConfig before = display_;
    if (window_mode() == WindowMode::Windowed) {
        SDL_GetWindowPosition(win_, &display_.window_x, &display_.window_y);
        SDL_GetWindowSize(win_, &display_.window_width, &display_.window_height);
    }
    const bool entering_fullscreen = config.mode != WindowMode::Windowed;
    if (!entering_fullscreen) SDL_SetWindowFullscreen(win_, 0);
    bool ok = false;
    switch (config.mode) {
    case WindowMode::Windowed: {
        SDL_SetWindowSize(win_, config.window_width, config.window_height);
        SDL_SetWindowPosition(win_, config.window_x < 0 ? SDL_WINDOWPOS_CENTERED : config.window_x,
                              config.window_y < 0 ? SDL_WINDOWPOS_CENTERED : config.window_y);
        ok = (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP) == 0;
        break;
    }
    case WindowMode::Borderless: {
        SDL_Rect bounds{};
        if (SDL_GetDisplayBounds(config.monitor, &bounds) == 0) SDL_SetWindowPosition(win_, bounds.x, bounds.y);
        ok = SDL_SetWindowFullscreen(win_, SDL_WINDOW_FULLSCREEN_DESKTOP) == 0;
        break;
    }
    case WindowMode::Fullscreen: {
        SDL_DisplayMode chosen{};
        bool found = false;
        const int count = SDL_GetNumDisplayModes(config.monitor);
        for (int i = 0; i < count && !found; ++i) {
            SDL_DisplayMode mode{};
            if (SDL_GetDisplayMode(config.monitor, i, &mode) != 0) continue;
            const bool size = (config.fullscreen_width == 0 && config.fullscreen_height == 0) ||
                              (mode.w == config.fullscreen_width && mode.h == config.fullscreen_height);
            const bool refresh = config.fullscreen_refresh == 0 || mode.refresh_rate == config.fullscreen_refresh;
            if (size && refresh) {
                chosen = mode;
                found = true;
            }
        }
        if (!found) {
            error = "this display no longer offers that mode";
            display_ = before;
            return false;
        }
        SDL_Rect bounds{};
        if (SDL_GetDisplayBounds(config.monitor, &bounds) == 0) SDL_SetWindowPosition(win_, bounds.x, bounds.y);
        ok = SDL_SetWindowDisplayMode(win_, &chosen) == 0 &&
             SDL_SetWindowFullscreen(win_, SDL_WINDOW_FULLSCREEN) == 0;
        if (ok) {
            SDL_DisplayMode actual{};
            ok = SDL_GetCurrentDisplayMode(config.monitor, &actual) == 0 && actual.w == chosen.w && actual.h == chosen.h &&
                 (config.fullscreen_refresh == 0 || actual.refresh_rate == config.fullscreen_refresh);
            if (ok) {
                display_.fullscreen_width = chosen.w;
                display_.fullscreen_height = chosen.h;
                display_.fullscreen_refresh = chosen.refresh_rate;
            }
        }
        break;
    }
    }
    const Uint32 flags = SDL_GetWindowFlags(win_);
    if (ok) {
        switch (config.mode) {
        case WindowMode::Windowed: ok = (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == 0; break;
        case WindowMode::Borderless: ok = (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP; break;
        case WindowMode::Fullscreen: ok = (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN; break;
        }
    }
    if (!ok) {
        error = std::string("the display mode could not be set: ") + SDL_GetError();
        SDL_SetWindowFullscreen(win_, 0);
        display_ = before;
        return false;
    }
    display_.mode = config.mode;
    display_.monitor = config.monitor;
    if (config.mode == WindowMode::Windowed) {
        display_.window_width = config.window_width;
        display_.window_height = config.window_height;
        display_.window_x = config.window_x;
        display_.window_y = config.window_y;
    }
    return true;
}

bool Renderer::apply_display(const DisplayConfig &config, std::string &error)
{
    if (!win_) {
        display_ = config;
        return true;
    }
    if (pending_) return false;  // finish the current trial first (Keep or Revert)
    previous_ = display_;
    if (!apply_output(config, error)) return false;
    trial_ = display_;
    pending_ = true;
    trial_deadline_ = SDL_GetTicks64() + 15000;
    return true;
}

void Renderer::poll_display_trial()
{
    if (pending_ && SDL_GetTicks64() >= trial_deadline_) revert_display();  // reached even while the game is paused
}

void Renderer::keep_display()
{
    pending_ = false;
    save_settings();
}

void Renderer::revert_display()
{
    if (!pending_) return;
    pending_ = false;
    std::string ignored;
    apply_output(previous_, ignored);
}

void Renderer::set_window_mode(WindowMode mode)
{
    if (!win_ || mode == display_.mode) return;
    DisplayConfig config = display_;
    config.mode = mode;
    if (mode == WindowMode::Windowed) {
        if (display_.window_width < 320 || display_.window_height < 240) {
            SDL_Rect usable{};
            SDL_GetDisplayUsableBounds(display_.monitor, &usable);
            config.window_width = std::min(1280, usable.w);
            config.window_height = std::min(720, usable.h);
        }
        if (config.window_x < 0 || config.window_y < 0) {
            config.window_x = config.window_y = -1;
        }
    }
    std::string ignored;
    if (apply_display(config, ignored)) keep_display();
}

// The settings file: "key value" lines. The old fullscreen 0/1 migrate to Windowed/Borderless. A new installation
// starts with the wide picture; a file from before the picture choice existed keeps its classic look.
void Renderer::default_display()
{
    display_ = DisplayConfig{};
    frame_view_ = FrameView::Wide;
    if (display_count() > 0) {
        SDL_Rect usable{};
        if (SDL_GetDisplayUsableBounds(0, &usable) == 0) {
            display_.window_width = std::min(1280, std::max(320, usable.w));
            display_.window_height = std::min(720, std::max(240, usable.h));
        }
    }
    display_.window_x = display_.window_y = -1;
}

void Renderer::load_settings()
{
    default_display();
    if (settings_.empty()) return;
    std::FILE *f = std::fopen(settings_.c_str(), "r");
    if (!f) return;
    char key[32], value[64];
    bool mode_set = false;
    bool frame_set = false;
    int legacy_fullscreen = -1;
    while (std::fscanf(f, "%31s %63s", key, value) == 2) {
        const std::string k = key, v = value;
        if (k == "mode") {
            display_.mode = v == "fullscreen" ? WindowMode::Fullscreen : v == "borderless" ? WindowMode::Borderless
                                                                                            : WindowMode::Windowed;
            mode_set = true;
        } else if (k == "monitor") display_.monitor = std::atoi(value);
        else if (k == "window_w") display_.window_width = std::atoi(value);
        else if (k == "window_h") display_.window_height = std::atoi(value);
        else if (k == "window_x") display_.window_x = std::atoi(value);
        else if (k == "window_y") display_.window_y = std::atoi(value);
        else if (k == "fullscreen_w") display_.fullscreen_width = std::atoi(value);
        else if (k == "fullscreen_h") display_.fullscreen_height = std::atoi(value);
        else if (k == "fullscreen_refresh") display_.fullscreen_refresh = std::atoi(value);
        else if (k == "filter") filter_ = v == "pixel" ? ScaleFilter::Pixel : v == "smooth" ? ScaleFilter::Smooth : ScaleFilter::Sharp;
        else if (k == "aspect") square_pixels_ = v == "square";
        else if (k == "frame") {
            frame_view_ = v == "wide" ? FrameView::Wide : FrameView::Classic;
            frame_set = true;
        }
        else if (k == "scanlines") scanlines_ = v == "1";
        else if (k == "fullscreen") legacy_fullscreen = std::atoi(value);
    }
    std::fclose(f);
    if (!frame_set) frame_view_ = FrameView::Classic;  // an older file: the picture it was played with
    if (!mode_set && legacy_fullscreen >= 0)
        display_.mode = legacy_fullscreen ? WindowMode::Borderless : WindowMode::Windowed;
    if (display_.monitor >= display_count()) display_.monitor = 0;
    // A saved fullscreen mode the display no longer offers: the window, on the next open.
    if (display_.mode == WindowMode::Fullscreen && display_.fullscreen_width &&
        display_modes(display_.monitor).empty()) display_.mode = WindowMode::Windowed;
}

void Renderer::save_settings()
{
    if (settings_.empty() || !win_ || safe_video_ || pending_) return;  // a trial never reaches the file
    if (window_mode() == WindowMode::Windowed) {
        SDL_GetWindowPosition(win_, &display_.window_x, &display_.window_y);
        SDL_GetWindowSize(win_, &display_.window_width, &display_.window_height);
    }
    const std::string temp = settings_ + ".tmp";
    std::FILE *f = std::fopen(temp.c_str(), "w");
    if (!f) return;
    const char *mode = display_.mode == WindowMode::Fullscreen ? "fullscreen"
                     : display_.mode == WindowMode::Borderless ? "borderless" : "windowed";
    std::fprintf(f, "mode %s\nmonitor %d\nwindow_w %d\nwindow_h %d\nwindow_x %d\nwindow_y %d\n"
                    "fullscreen_w %d\nfullscreen_h %d\nfullscreen_refresh %d\nframe %s\nfilter %s\naspect %s\n"
                    "scanlines %d\n",
                 mode, display_.monitor, display_.window_width, display_.window_height, display_.window_x,
                 display_.window_y, display_.fullscreen_width, display_.fullscreen_height,
                 display_.fullscreen_refresh, frame_view_ == FrameView::Wide ? "wide" : "classic",
                 filter_ == ScaleFilter::Pixel ? "pixel" : filter_ == ScaleFilter::Smooth ? "smooth" : "sharp",
                 square_pixels_ ? "square" : "4:3", scanlines_ ? 1 : 0);
    if (std::fclose(f) != 0) return;
    std::error_code ec;
    std::filesystem::rename(temp, settings_, ec);
}

}  // namespace wwf
