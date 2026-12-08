#pragma once

#include "core.h"
#include <algorithm>

namespace wwf {

// Two sliding surfaces in the game's logical viewport. The owner switches the
// underlying page on impact and allows opening once its first frame is ready.
class StoneTransition {
public:
    static constexpr int whoosh = 0x00b0, crash = 0x0509; // DCS, separate effects tracks
    struct Rect { int x, y, w, h; };
    enum class Event { none, impact, opening };

    void start() { progress_ = 0; phase_ = Phase::closing; }
    void start_closed() { progress_ = ticks; phase_ = Phase::closed; }
    bool active() const { return phase_ != Phase::idle; }
    bool covered() const { return phase_ == Phase::closed; }
    bool closing() const { return phase_ == Phase::closing; }

    Event advance(bool ready)
    {
        if (phase_ == Phase::closing && ++progress_ == ticks) {
            phase_ = Phase::closed;
            return Event::impact;
        }
        if (phase_ == Phase::closed && ready) {
            phase_ = Phase::opening;
            --progress_;
            return Event::opening;
        }
        if (phase_ == Phase::opening && --progress_ == 0) phase_ = Phase::idle;
        return Event::none;
    }

    // Crop the original artwork around its seam for a smaller window. All
    // coordinates refer to a rectangle contained in the logical framebuffer.
    void draw(uint32_t *frame, const uint32_t *stone, Rect area) const
    {
        if (!progress_) return;
        const int left = area.w / 2, right = area.w - left;
        const int left_visible = left * progress_ / ticks;
        const int right_visible = right * progress_ / ticks;
        for (int y = 0; y < area.h; ++y) {
            const auto *seam = stone + ((kScreenH - area.h) / 2 + y) * kScreenW + kScreenW / 2;
            auto *out = frame + (area.y + y) * kScreenW + area.x;
            std::copy_n(seam - left_visible, left_visible, out);
            std::copy_n(seam, right_visible, out + area.w - right_visible);
        }
    }

    // The same doors onto a canvas wider than the artwork (the wide picture): the stone widens across the canvas (the
    // halves still meet at its middle), so the doors reach the wide edges and cover the whole picture at the impact.
    void draw_scaled(uint32_t *frame, const uint32_t *stone, Rect area, int canvas_w) const
    {
        if (!progress_ || area.w <= 0 || area.h <= 0 || canvas_w <= 0) return;
        const int left = area.w / 2, right = area.w - left;
        const int left_visible = left * progress_ / ticks;
        const int right_visible = right * progress_ / ticks;
        for (int y = 0; y < area.h; ++y) {
            const auto *art = stone + ((kScreenH - area.h) / 2 + y) * kScreenW;
            auto *out = frame + static_cast<size_t>(area.y + y) * canvas_w + area.x;
            for (int x = 0; x < area.w; ++x) {
                const int classic = x * kScreenW / area.w;  // the artwork column this canvas column shows
                if (classic < left_visible) out[x] = art[kScreenW / 2 - left_visible + classic];
                else if (classic >= area.w - right_visible) out[x] = art[kScreenW / 2 + (classic - (area.w - right_visible))];
            }
        }
    }
private:
    enum class Phase { idle, closing, closed, opening };
    static constexpr int ticks = 10;
    Phase phase_ = Phase::idle;
    int progress_ = 0;
};

} // namespace wwf
