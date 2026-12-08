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
    if (safe_video_) default_display();
    else load_settings();
    const int open_w = std::clamp(display_.window_width, 320, 3840);
    const int open_h = std::clamp(display_.window_height, 240, 2160);
    const bool centered = display_.window_x == -1 && display_.window_y == -1;
    const int open_x = centered ? SDL_WINDOWPOS_CENTERED_DISPLAY(display_.monitor) : display_.window_x;
    const int open_y = centered ? SDL_WINDOWPOS_CENTERED_DISPLAY(display_.monitor) : display_.window_y;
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
    std::string display_error;
    if (!apply_output(display_, display_error)) {
        std::fprintf(stderr, "Saved display mode could not be applied: %s\n", display_error.c_str());
        auto windowed = display_;
        windowed.mode = WindowMode::Windowed;
        restore_output(windowed);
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
        picture_placement(ow, oh, pic_w_ > 0 ? pic_w_ : gw_, pic_h_ > 0 ? pic_h_ : gh_, gw_, gh_, display_.square_pixels,
                          display_.filter == ScaleFilter::Pixel);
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

void Renderer::start_screen_change(FramePixels outgoing, const std::vector<uint32_t> &art)
{
    if (art.size() != kScreenW * kScreenH || !outgoing.data) return;
    outgoing_w_ = outgoing.width;
    outgoing_h_ = outgoing.height;
    const size_t n = static_cast<size_t>(outgoing_w_) * outgoing_h_;
    // If another handoff starts during this one, close over the picture the player actually sees.
    const bool same_picture = curtain_.active() && pic_w_ == outgoing_w_ && pic_h_ == outgoing_h_ && composed_.size() == n;
    const auto *frame = same_picture ? composed_.data() : outgoing.data;
    outgoing_.assign(frame, frame + n);
    door_art_ = art; // the outgoing session and its menu can now be destroyed
    composed_ = outgoing_;
    curtain_.start();
    cues_.push_back(StoneTransition::whoosh);
    next_tick_ = SDL_GetPerformanceCounter();
}

void Renderer::reveal_from_stone(const std::vector<uint32_t> &art)
{
    if (art.size() != kScreenW * kScreenH) return;
    door_art_ = art;
    composed_ = art;
    curtain_.start_closed();
    next_tick_ = 0;
}

bool Renderer::cover_for_handoff(FramePixels outgoing, const std::vector<uint32_t> &art,
                                 const std::function<void()> &pump_audio)
{
    start_screen_change(outgoing, art);
    while (curtain_.active() && !curtain_.covered()) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) return false;
            if (event.type == SDL_RENDER_DEVICE_RESET || event.type == SDL_RENDER_TARGETS_RESET) reset_video_textures();
        }
        poll_display_trial();
        present(outgoing.data, outgoing.width, outgoing.height, false);
        pump_audio();
        SDL_Delay(1);
    }
    next_tick_ = 0; // restart the UI clock after constructing the next session
    return true;
}

void Renderer::present(const uint32_t *argb, int width, int height, bool ready)
{
    if (curtain_.active()) {
        const Uint64 now = SDL_GetPerformanceCounter();
        const Uint64 tick = static_cast<Uint64>(SDL_GetPerformanceFrequency() / kArcadeHz);
        if (!next_tick_) next_tick_ = now + tick;
        if (now >= next_tick_) {
            // Never skip the moving doors or the fully covered frame after a slow mode or session change.
            next_tick_ = now + tick;
            const auto event = curtain_.advance(ready);
            if (event == StoneTransition::Event::impact) cues_.push_back(StoneTransition::crash);
            if (event == StoneTransition::Event::opening) cues_.push_back(StoneTransition::whoosh);
        }
        if (curtain_.active()) {
            // The doors are drawn on the picture being presented (the classic canvas or the wide one): on the wide
            // canvas the stone art is stretched across it, so the halves reach the wide edges.
            if (curtain_.closing()) {
                width = outgoing_w_;
                height = outgoing_h_;
                argb = outgoing_.data();
            }
            const size_t n = static_cast<size_t>(width) * height;
            composed_.assign(argb, argb + n);
            curtain_.draw(composed_.data(), door_art_.data(), width, StoneTransition::Rect{0, 0, kScreenW, kScreenH});
            argb = composed_.data();
        }
    }
    if (!ensure_picture(width, height)) return;
    SDL_UpdateTexture(tex_, nullptr, argb, width * static_cast<int>(sizeof(uint32_t)));
    const SDL_Rect dst = picture_rect();
    SDL_SetRenderTarget(ren_, nullptr);
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    if (display_.filter == ScaleFilter::Smooth) {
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
    if (display_.scanlines && ensure_scanlines()) SDL_RenderCopy(ren_, scan_, nullptr, &dst);
    SDL_RenderPresent(ren_);
}

void Renderer::toggle_aspect()
{
    if (pending_) return;
    display_.square_pixels = !display_.square_pixels;
    save_settings();
}

void Renderer::set_frame_view(FrameView view)
{
    if (pending_ || view == display_.frame_view) return;
    display_.frame_view = view;
    save_settings();
}

void Renderer::cycle_filter()
{
    if (pending_) return;
    display_.filter = display_.filter == ScaleFilter::Sharp ? ScaleFilter::Pixel
            : display_.filter == ScaleFilter::Pixel ? ScaleFilter::Smooth
                                            : ScaleFilter::Sharp;
    save_settings();
}

void Renderer::toggle_scanlines()
{
    if (pending_) return;
    display_.scanlines = !display_.scanlines;
    save_settings();
}

void Renderer::reset_video_textures()
{
    if (scan_) SDL_DestroyTexture(scan_);
    if (pre_) SDL_DestroyTexture(pre_);
    if (tex_) SDL_DestroyTexture(tex_);
    scan_ = pre_ = tex_ = nullptr;
    pre_w_ = pre_h_ = 0;
}

WindowMode Renderer::window_mode() const
{
    if (!win_) return display_.mode;
    const Uint32 flags = SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (flags == SDL_WINDOW_FULLSCREEN_DESKTOP) return WindowMode::Borderless;
    if (flags == SDL_WINDOW_FULLSCREEN) return WindowMode::Fullscreen;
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
        if (a.width != b.width) return a.width > b.width;
        if (a.height != b.height) return a.height > b.height;
        return a.refresh > b.refresh;
    });
    modes.erase(std::unique(modes.begin(), modes.end(), [](const DisplayModeInfo &a, const DisplayModeInfo &b) {
        return a.width == b.width && a.height == b.height && a.refresh == b.refresh;
    }), modes.end());
    return modes;
}

DisplayModeInfo Renderer::desktop_mode(int monitor)
{
    SDL_DisplayMode mode{};
    return SDL_GetDesktopDisplayMode(monitor, &mode) == 0 ? DisplayModeInfo{mode.w, mode.h, mode.refresh_rate}
                                                         : DisplayModeInfo{};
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

// SDL ignores window placement while fullscreen. Leave the old mode before moving to the requested monitor.
bool Renderer::apply_output(DisplayConfig config, std::string &error)
{
    if (!win_) return false;
    const auto sdl_error = [&](const char *operation) {
        error = std::string(operation) + ": " + SDL_GetError();
        return false;
    };
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(config.monitor, &usable) != 0)
        return sdl_error("Selected monitor");
    if (window_mode() != WindowMode::Windowed && SDL_SetWindowFullscreen(win_, 0) != 0)
        return sdl_error("Leave fullscreen");

    if (config.mode == WindowMode::Windowed) {
        int top = 0, left = 0, bottom = 0, right = 0;
        SDL_GetWindowBordersSize(win_, &top, &left, &bottom, &right);
        const int max_w = std::max(1, usable.w - left - right);
        const int max_h = std::max(1, usable.h - top - bottom);
        config.window_width = std::clamp(config.window_width, std::min(320, max_w), max_w);
        config.window_height = std::clamp(config.window_height, std::min(240, max_h), max_h);
        SDL_SetWindowSize(win_, config.window_width, config.window_height);
        const int min_x = usable.x + left, max_x = min_x + max_w - config.window_width;
        const int min_y = usable.y + top, max_y = min_y + max_h - config.window_height;
        const bool center = SDL_GetWindowDisplayIndex(win_) != config.monitor ||
                            (config.window_x == -1 && config.window_y == -1);
        SDL_SetWindowPosition(win_, center ? SDL_WINDOWPOS_CENTERED_DISPLAY(config.monitor)
                                           : std::clamp(config.window_x, min_x, max_x),
                              center ? SDL_WINDOWPOS_CENTERED_DISPLAY(config.monitor)
                                           : std::clamp(config.window_y, min_y, max_y));
        SDL_GetWindowPosition(win_, &config.window_x, &config.window_y);
        SDL_GetWindowSize(win_, &config.window_width, &config.window_height);
    } else {
        if (SDL_GetWindowDisplayIndex(win_) != config.monitor) {
            SDL_SetWindowPosition(win_, SDL_WINDOWPOS_CENTERED_DISPLAY(config.monitor),
                                  SDL_WINDOWPOS_CENTERED_DISPLAY(config.monitor));
            if (SDL_GetWindowDisplayIndex(win_) != config.monitor) {
                error = "The window could not move to the selected monitor";
                return false;
            }
        }
        if (config.mode == WindowMode::Borderless) {
            if (SDL_SetWindowFullscreen(win_, SDL_WINDOW_FULLSCREEN_DESKTOP) != 0)
                return sdl_error("Enter borderless mode");
        } else {
            const auto matches = [&](const SDL_DisplayMode &mode) {
                const bool size = config.fullscreen_width == 0 ||
                                  (mode.w == config.fullscreen_width && mode.h == config.fullscreen_height);
                return size && (!config.fullscreen_refresh || mode.refresh_rate == config.fullscreen_refresh);
            };
            SDL_DisplayMode desktop{};
            std::vector<SDL_DisplayMode> modes;
            if (SDL_GetDesktopDisplayMode(config.monitor, &desktop) == 0 && matches(desktop))
                modes.push_back(desktop);  // Prefer the desktop pixel format and timing for a matching request.
            const int count = SDL_GetNumDisplayModes(config.monitor);
            for (int i = 0; i < count; ++i) {
                SDL_DisplayMode mode{};
                if (SDL_GetDisplayMode(config.monitor, i, &mode) != 0 || !matches(mode)) continue;
                if (std::none_of(modes.begin(), modes.end(), [&](const SDL_DisplayMode &other) {
                        return other.w == mode.w && other.h == mode.h && other.refresh_rate == mode.refresh_rate &&
                               other.format == mode.format;
                    })) modes.push_back(mode);
            }
            if (modes.empty()) {
                error = "The selected monitor no longer offers that resolution and refresh rate";
                return false;
            }
            bool entered = false;
            for (const auto &mode : modes) {
                if (SDL_SetWindowDisplayMode(win_, &mode) != 0 || SDL_SetWindowFullscreen(win_, SDL_WINDOW_FULLSCREEN) != 0) {
                    sdl_error("Enter exclusive fullscreen");
                    continue;
                }
                SDL_DisplayMode actual{};
                if (SDL_GetCurrentDisplayMode(config.monitor, &actual) == 0 &&
                    actual.w == mode.w && actual.h == mode.h &&
                    (!mode.refresh_rate || actual.refresh_rate == mode.refresh_rate)) {
                    config.fullscreen_width = actual.w;
                    config.fullscreen_height = actual.h;
                    config.fullscreen_refresh = actual.refresh_rate;
                    entered = true;
                    break;
                }
                error = "The monitor switched to a different display mode";
                if (SDL_SetWindowFullscreen(win_, 0) != 0) return sdl_error("Leave rejected fullscreen");
            }
            if (!entered) return false;
        }
        config.last_fullscreen = config.mode;
    }
    if (window_mode() != config.mode || SDL_GetWindowDisplayIndex(win_) != config.monitor) {
        error = "The window is not in the requested mode on the selected monitor";
        return false;
    }
    display_ = config;
    error.clear();
    return true;
}

void Renderer::sync_window_geometry()
{
    if (!win_ || pending_ || window_mode() != WindowMode::Windowed ||
        (SDL_GetWindowFlags(win_) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED))) return;
    const int monitor = SDL_GetWindowDisplayIndex(win_);
    if (monitor < 0) return;
    display_.monitor = monitor;
    SDL_GetWindowPosition(win_, &display_.window_x, &display_.window_y);
    SDL_GetWindowSize(win_, &display_.window_width, &display_.window_height);
}

void Renderer::restore_output(const DisplayConfig &config)
{
    std::string error;
    if (apply_output(config, error)) return;
    std::fprintf(stderr, "Could not restore display mode: %s\n", error.c_str());
    auto fallback = config;
    fallback.mode = WindowMode::Windowed;
    fallback.monitor = 0;
    fallback.window_width = 1280;
    fallback.window_height = 720;
    fallback.window_x = fallback.window_y = -1;
    if (!apply_output(fallback, error)) {
        std::fprintf(stderr, "Could not open the fallback window: %s\n", error.c_str());
        display_.mode = window_mode();
        sync_window_geometry();
    }
}

bool Renderer::apply_display(const DisplayConfig &config, std::string &error)
{
    error.clear();
    if (pending_) return false;
    if (!win_) {
        display_ = config;
        return true;
    }
    sync_window_geometry();
    if (config.same_output(display_)) {
        display_ = config;
        sync_window_geometry();
        save_settings();
        return true;
    }
    previous_ = display_;
    if (!apply_output(config, error)) {
        restore_output(previous_);
        return false;
    }
    pending_ = true;
    trial_deadline_ = SDL_GetTicks64() + 15000;
    return true;
}

bool Renderer::try_toggle_fullscreen(std::string &error)
{
    if (!win_ || pending_) return false;
    sync_window_geometry();
    auto next = display_;
    next.mode = window_mode() == WindowMode::Windowed ? display_.last_fullscreen : WindowMode::Windowed;
    return apply_display(next, error);
}

void Renderer::poll_display_trial()
{
    if (pending_ && SDL_GetTicks64() >= trial_deadline_) revert_display();
}

void Renderer::keep_display()
{
    if (!pending_) return;
    pending_ = false;
    save_settings();
}

void Renderer::revert_display()
{
    if (!pending_) return;
    pending_ = false;
    restore_output(previous_);
}

// The settings file: "key value" lines. The old fullscreen 0/1 migrate to Windowed/Borderless. A new installation
// starts with the wide picture; a file from before the picture choice existed keeps its classic look.
void Renderer::default_display()
{
    display_ = DisplayConfig{};
    display_.frame_view = FrameView::Wide;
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
    bool last_fullscreen_set = false;
    int legacy_fullscreen = -1;
    while (std::fscanf(f, "%31s %63s", key, value) == 2) {
        const std::string k = key, v = value;
        if (k == "mode") {
            display_.mode = v == "fullscreen" ? WindowMode::Fullscreen : v == "borderless" ? WindowMode::Borderless
                                                                                            : WindowMode::Windowed;
            mode_set = true;
        } else if (k == "last_fullscreen") {
            display_.last_fullscreen = v == "fullscreen" ? WindowMode::Fullscreen : WindowMode::Borderless;
            last_fullscreen_set = true;
        } else if (k == "monitor") display_.monitor = std::atoi(value);
        else if (k == "window_w") display_.window_width = std::atoi(value);
        else if (k == "window_h") display_.window_height = std::atoi(value);
        else if (k == "window_x") display_.window_x = std::atoi(value);
        else if (k == "window_y") display_.window_y = std::atoi(value);
        else if (k == "fullscreen_w") display_.fullscreen_width = std::atoi(value);
        else if (k == "fullscreen_h") display_.fullscreen_height = std::atoi(value);
        else if (k == "fullscreen_refresh") display_.fullscreen_refresh = std::atoi(value);
        else if (k == "filter") display_.filter = v == "pixel" ? ScaleFilter::Pixel : v == "smooth" ? ScaleFilter::Smooth : ScaleFilter::Sharp;
        else if (k == "aspect") display_.square_pixels = v == "square";
        else if (k == "frame") {
            display_.frame_view = v == "wide" ? FrameView::Wide : FrameView::Classic;
            frame_set = true;
        }
        else if (k == "scanlines") display_.scanlines = v == "1";
        else if (k == "fullscreen") legacy_fullscreen = std::atoi(value);
    }
    std::fclose(f);
    if (!frame_set) display_.frame_view = FrameView::Classic;  // an older file: the picture it was played with
    if (!mode_set && legacy_fullscreen >= 0)
        display_.mode = legacy_fullscreen ? WindowMode::Borderless : WindowMode::Windowed;
    if (!last_fullscreen_set && display_.mode != WindowMode::Windowed)
        display_.last_fullscreen = display_.mode;
    if (display_.monitor < 0 || display_.monitor >= display_count()) {
        display_.monitor = 0;
        display_.mode = WindowMode::Windowed;
        display_.window_x = display_.window_y = -1;
    }
    // A saved fullscreen mode the display no longer offers: the window, on the next open.
    if (display_.mode == WindowMode::Fullscreen && display_.fullscreen_width &&
        display_modes(display_.monitor).empty()) display_.mode = WindowMode::Windowed;
}

void Renderer::save_settings()
{
    if (settings_.empty() || !win_ || safe_video_ || pending_) return;  // a trial never reaches the file
    sync_window_geometry();
    const std::string temp = settings_ + ".tmp";
    std::FILE *f = std::fopen(temp.c_str(), "w");
    if (!f) return;
    const char *mode = display_.mode == WindowMode::Fullscreen ? "fullscreen"
                     : display_.mode == WindowMode::Borderless ? "borderless" : "windowed";
    const char *last_fullscreen = display_.last_fullscreen == WindowMode::Fullscreen ? "fullscreen" : "borderless";
    std::fprintf(f, "mode %s\nlast_fullscreen %s\nmonitor %d\nwindow_w %d\nwindow_h %d\nwindow_x %d\nwindow_y %d\n"
                    "fullscreen_w %d\nfullscreen_h %d\nfullscreen_refresh %d\nframe %s\nfilter %s\naspect %s\n"
                    "scanlines %d\n",
                 mode, last_fullscreen, display_.monitor, display_.window_width, display_.window_height, display_.window_x,
                 display_.window_y, display_.fullscreen_width, display_.fullscreen_height,
                 display_.fullscreen_refresh, display_.frame_view == FrameView::Wide ? "wide" : "classic",
                 display_.filter == ScaleFilter::Pixel ? "pixel" : display_.filter == ScaleFilter::Smooth ? "smooth" : "sharp",
                 display_.square_pixels ? "square" : "4:3", display_.scanlines ? 1 : 0);
    if (std::fclose(f) != 0) return;
    std::error_code ec;
    std::filesystem::rename(temp, settings_, ec);
}

}  // namespace wwf
