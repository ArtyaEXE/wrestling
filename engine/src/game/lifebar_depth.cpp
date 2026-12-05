// Positions of the foreground HUD sprites depend on which side of the depth threshold the camera occupies.
#include "game/match_clock.h"
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace match_clock {
DepthAddresses depth;
native::Probe forwarded("life bars: shifted forward"), restored("life bars: shifted back"),
    steady("life bars: unchanged"), shifted("life bars: sprite moved");
}

void bind_lifebar_depth(const Symbols &s)
{
    match_clock::depth = {s("WORLDTLY"), s("ZFLIP_POS_VAR"), s("LAST_FLIP"), s("OBJLST"),
        s("SHIFT_BARS_IN_Z"), s("SHIFT_BARS_IN_Z_MOTION"), s("PRCLSP")};
}

void shift_lifebar_depth(gsp_t *c, bool start)
{
    using namespace match_clock;
    constexpr int kBackgroundZ = 200, kForward = 0x1800;
    static native::Probe camera_state("life bars: used camera coordinates");
    native::hit(camera_state);
    if (start) wr_word(c, depth.last, 0);
    const auto camera = static_cast<int32_t>(rd_long(c, depth.camera));
    const auto threshold = static_cast<int32_t>(rd_long(c, depth.threshold));
    const bool forward = camera >= threshold;
    if (forward == (read_raw(c, depth.last, 16) != 0)) {
        native::hit(steady);
        return;
    }
    native::hit(forward ? forwarded : restored);
    wr_word(c, depth.last, forward);
    const int from = forward ? 0 : kForward;
    const int change = forward ? kForward : -kForward;
    for (auto sprite = rd_long(c, depth.objects); sprite; sprite = rd_long(c, sprite)) {
        const auto field = sprite + eq::display::OZPOS;
        const auto z = static_cast<int16_t>(read_raw(c, field, 16));
        if (z < kBackgroundZ + from || z > int(kLifebarNameZ) + from) continue;
        native::hit(shifted);
        wr_word(c, field, z + change);
    }
}
} // namespace wwf::game
