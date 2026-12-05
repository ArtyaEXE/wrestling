// ROPES.ASM: animate a track using explicit script, sequence and sprite addresses.
#include "game/rope_task.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace rope_animation {
native::Probe bad("fastanic: bad image"), image_ok("fastanic: applied"),
    idle("rope_update: no script / no object"), hold("rope_update: holds the frame"),
    frame("rope_update: next frame"), redirect("rope_update: sequence goto"), repeat("rope_update: sequence repeated"),
    advance("rope_update: next sequence"), script_jump("rope_update: script goto"), end("rope_update: end of script"),
    single("rope_update: front/back rope (one image)"), pair("rope_update: side rope (two images)");
}
namespace {
namespace D = eq::display;
namespace R = eq::ropes_asm;
namespace I = eq::sys;
using namespace rope_animation;

int rope_count(gsp_t *c, uint32_t address)
{
    return static_cast<int16_t>(read_raw(c, address, 16));
}

void apply_rope_image(gsp_t *c, uint32_t object, uint32_t image)
{
    if (image < I::ROM) {
        // The release ERRORLOG returns without changing the image or the track.
        native::hit(bad);
        return;
    }
    native::hit(image_ok);
    wr_long(c, object + D::ODOFF, rd_long(c, image + I::IANIOFF));
    wr_long(c, object + D::OIMG, image);
    wr_long(c, object + D::OSIZE, rd_long(c, image));
    wr_long(c, object + D::OSAG, rd_long(c, image + I::ISAG));
    write_raw(c, object + D::OCTRL + 7, 5, read_raw(c, image + I::ICTRL + 7, 5));
}

uint32_t show_rope_frame(gsp_t *c, uint32_t track, uint32_t upper, uint32_t cursor, int duration)
{
    native::hit(frame);
    wr_word(c, track + R::PD_SQCNT, duration);
    const auto image = rd_long(c, cursor);
    const auto lower_object = rd_long(c, track + R::PD_OBJ2);
    if (read_raw(c, upper + D::OID, 16) & (1u << eq::game::SUBHORZ_BIT)) {
        native::hit(single);
        apply_rope_image(c, upper, image);
        apply_rope_image(c, lower_object, image);
    } else {
        native::hit(pair);
        apply_rope_image(c, upper, rd_long(c, image));
        apply_rope_image(c, lower_object, rd_long(c, image + 32));
    }
    wr_long(c, track + R::PD_SQPTR, cursor + 32);
    return lower_object;
}

} // namespace

uint32_t tick_rope_track(gsp_t *c, uint32_t track, uint32_t previous_sprite)
{
    const auto ticks = rope_count(c, track + R::PD_SQCNT);
    if (!ticks) { native::hit(idle); return previous_sprite; }

    const auto upper = rd_long(c, track);
    if (!upper) { native::hit(idle); return 0; }
    if (ticks != 1) {
        native::hit(hold);
        wr_word(c, track + R::PD_SQCNT, ticks - 1);
        return upper;
    }

    for (;;) {
        const auto sequence = rd_long(c, track + R::PD_SQPTR);
        const auto duration = rope_count(c, sequence);
        if (duration > 0) return show_rope_frame(c, track, upper, sequence + 16, duration);
        if (duration < 0) {
            native::hit(redirect);
            wr_long(c, track + R::PD_SQPTR, rd_long(c, sequence + 16));
            continue;
        }
        auto script = rd_long(c, track + R::PD_SCPTR);
        auto repeats = rope_count(c, track + R::PD_SCCNT) - 1;
        if (!repeats) {
            do {
                native::hit(advance);
                script += 48;
                wr_long(c, track + R::PD_SCPTR, script);
                repeats = rope_count(c, script);
                if (!repeats) {
                    native::hit(end);
                    // Count and priority are adjacent words.
                    wr_long(c, track + R::PD_SQCNT, 0);
                    return upper;
                }
                if (repeats < 0) {
                    native::hit(script_jump);
                    script = rd_long(c, script + 16);
                    wr_long(c, track + R::PD_SCPTR, script);
                }
            } while (repeats < 0);
        }
        native::hit(repeat);
        wr_word(c, track + R::PD_SCCNT, repeats);
        wr_long(c, track + R::PD_SQPTR, rd_long(c, script + 16));
    }
}

} // namespace wwf::game
