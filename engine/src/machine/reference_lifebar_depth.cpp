// LIFEBAR.ASM: change the depth of the HUD sprites when the camera crosses ZFLIP_POS_VAR.
#include "game/lifebar.h"
#include "game/match_clock.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using namespace match_clock;
constexpr uint32_t kBackgroundZ = 200, kForward = 0x1800;

void shift_sprites(gsp_t *c, bool forward)
{
    c->r[A2] = kBackgroundZ + (forward ? 0 : kForward);
    c->r[A3] = kLifebarNameZ + (forward ? 0 : kForward);
    c->r[A4] = kForward;
    c->r[A8] = rd_long(c, depth.objects);
    while (c->r[A8]) {
        const auto zpos = c->r[A8] + eq::display::OZPOS;
        c->r[A1] = rd_word(c, zpos);
        gsp_sub(c, c->r[A1], c->r[A2], 0);
        if (!(c->n ^ c->v)) {
            gsp_sub(c, c->r[A1], c->r[A3], 0);
            if ((c->n ^ c->v) || c->z) {
                native::hit(shifted);
                c->r[A1] = forward ? gsp_add(c, c->r[A1], kForward, 0) : gsp_sub(c, c->r[A1], kForward, 0);
                wr_word(c, zpos, c->r[A1]);
            }
        }
        c->r[A8] = rd_long(c, c->r[A8]);
    }
}

int check_camera(gsp_t *c)
{
    c->r[A1] = rd_long(c, depth.threshold);
    gsp_sub(c, rd_long(c, depth.camera), c->r[A1], 0);
    const bool forward = !(c->n ^ c->v);
    const bool already_forward = rd_word(c, depth.last) != 0;
    if (forward != already_forward) {
        native::hit(forward ? forwarded : restored);
        wr_word(c, depth.last, forward);
        shift_sprites(c, forward);
    } else {
        native::hit(steady);
    }
    GSP_NZ(c, depth.loop);
    c->v = 0;
    return sleep(c, LoopSleep{depth.sleeper}, 4, depth.loop);
}

int start_depth(gsp_t *c)
{
    wr_word(c, depth.last, 0);
    return check_camera(c);
}
} // namespace

bool register_lifebar_depth(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_lifebar_depth(s);
    if (!error.empty()) return false;
    if (!register_native_entry(depth.start, start_depth, "SHIFT_BARS_IN_Z") ||
        !register_native_entry(depth.loop, check_camera, "SHIFT_BARS_IN_Z_MOTION")) {
        error = "cannot register life bar depth";
        return false;
    }
    return true;
}
} // namespace wwf::game
