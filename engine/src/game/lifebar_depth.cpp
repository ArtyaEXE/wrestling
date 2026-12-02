// LIFEBAR.ASM: change the depth of the HUD sprites when the camera crosses ZFLIP_POS_VAR.
#include "game/lifebar.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t camera, threshold, last, objects, loop, sleeper; } depth;
constexpr uint32_t kBackgroundZ = 200, kForward = 0x1800; // bak_z, name_z, Z_FORWARD
native::Probe forwarded("life bars: shifted forward"), restored("life bars: shifted back"),
              steady("life bars: unchanged"), shifted("life bars: sprite moved");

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
    depth = {s("WORLDTLY"), s("ZFLIP_POS_VAR"), s("LAST_FLIP"), s("OBJLST"), s("SHIFT_BARS_IN_Z_MOTION"), s("PRCLSP")};
    const auto start = s("SHIFT_BARS_IN_Z");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(start, start_depth, "SHIFT_BARS_IN_Z") ||
        !gsp_native_register_entry(depth.loop, check_camera, "SHIFT_BARS_IN_Z_MOTION")) {
        error = "cannot register life bar depth";
        return false;
    }
    return true;
}
} // namespace wwf::game
