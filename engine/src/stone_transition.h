#pragma once

#include "core.h"
#include <algorithm>

namespace wwf {

// The stone doors: two surfaces of the same artwork sliding in from the picture's edges, meeting on its middle line.
// One component for every transition (the front menu, the way into a match and the lobby): the caller draws it onto
// the picture it presents — the classic 400x254 canvas or the wide 533x254 one — with the same geometry.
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

    // Draw the doors onto a canvas of canvas_w pixels a row (the classic 400x254 picture or the wide 533x254 one).
    // `area` is in the classic picture's coordinates: a full-frame transition uses {0, 0, kScreenW, kScreenH}; the
    // controls panel keeps its smaller rectangle. On a wider canvas the area widens with the picture. Both doors move
    // by one scale (progress/ticks of their half) and meet on the area's middle line; the artwork is read around its
    // seam, inside its own bounds, separately for each door.
    void draw(uint32_t *frame, const uint32_t *stone, int canvas_w, Rect area) const
    {
        if (!progress_ || !frame || !stone || canvas_w <= 0 || area.w <= 0 || area.h <= 0) return;
        const int left = area.w / 2, right = area.w - left;
        const int left_visible = left * progress_ / ticks;
        const int right_visible = right * progress_ / ticks;
        const int rows = std::min(area.h, kScreenH);
        const int art_y = (kScreenH - area.h) / 2;
        const int dest_x0 = area.x * canvas_w / kScreenW;
        const int dest_x1 = (area.x + area.w) * canvas_w / kScreenW;
        for (int y = 0; y < rows; ++y) {
            const int dest_y = area.y + y;
            if (dest_y < 0 || dest_y >= kScreenH || art_y + y < 0 || art_y + y >= kScreenH) continue;
            const uint32_t *art = stone + static_cast<size_t>(art_y + y) * kScreenW;
            uint32_t *out = frame + static_cast<size_t>(dest_y) * canvas_w;
            for (int x = std::max(0, dest_x0); x < dest_x1 && x < canvas_w; ++x) {
                const int classic = x * kScreenW / canvas_w;  // the classic picture column this canvas column shows
                const int local = classic - area.x;
                if (local < 0) continue;
                if (local < left_visible)
                    out[x] = art[kScreenW / 2 - left_visible + local];
                else if (local >= area.w - right_visible)
                    out[x] = art[kScreenW / 2 + (local - (area.w - right_visible))];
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
