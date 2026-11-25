// PROGRESS.ASM: stepping arena and crowd animations and updating their display objects.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kScriptTime = 32, kScriptFrame = 48;
constexpr uint32_t kSetupFrame = 0xff9b12c0u, kWake = 0xff9b16e0u, kFrame = 0xff9b1740u,
                   kAfterImage = 0xff9b17c0u, kAfterError = 0xff9b1b40u;
struct { uint32_t animate, image, sleep, error; } crowd;
native::Probe tick("ANIM_CROWD: a tick"), frame("ANIM_CROWD: a new frame"),
    end("ANIM_CROWD: the end (the original)"), applied("ANIBOBJ_B: image"), invalid("ANIBOBJ_B: invalid image");

int setup_animation(gsp_t *c)
{
    c->r[A4] = gsp_add(c, c->r[A13], eq::mproc::PDATA, 0);
    gsp_st(c, c->r[A4], 1, c->r[A1]);
    c->r[A1] = 1;
    gsp_st(c, c->r[A4] + kScriptTime, 0, 1);
    return native::call_original(c, crowd.animate, kSetupFrame);
}

int setup_frame(gsp_t *c)
{
    c->r[A0] = native::mov_ld(c, c->r[A4] + kScriptFrame, 1);
    c->pc = crowd.image;
    return 1;
}

int next_tick(gsp_t *c)
{
    return sleep(c, crowd.sleep, 1, kWake);
}

int advance_animation(gsp_t *c)
{
    native::hit(tick);
    c->r[A4] = gsp_add(c, c->r[A13], eq::mproc::PDATA, 0);
    return native::call_original(c, crowd.animate, kFrame);
}

int end_animation(gsp_t *c)
{
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = crowd.image; // Instruction after the process return.
    return 1;
}

int frame_ready(gsp_t *c)
{
    if (c->n) {
        native::hit(end);
        return end_animation(c);
    }
    if (!c->z) return next_tick(c);
    native::hit(frame);
    c->r[A10] = c->r[A0] = native::mov_ld(c, c->r[A4] + kScriptFrame, 1);
    return native::call_original(c, crowd.image, kAfterImage);
}

int return_image(gsp_t *c)
{
    native::pop_regs(c, {A5, A4, A3, A2});
    return returns(c);
}

int restore_after_error(gsp_t *c)
{
    native::pop_regs(c, {A2, A1});
    return return_image(c);
}

int apply_image(gsp_t *c)
{
    namespace D = eq::display;
    const auto object = c->r[A8], image = c->r[A0];
    const auto flags = rd_word(c, object + D::OFLAGS);
    gsp_st(c, object + D::OFLAGS, 0, flags & ~D::M_BOBJ);
    c->r[A1] = rd_word(c, object + D::OCTRL);
    native::push_regs(c, {A2, A3, A4, A5});
    gsp_sub(c, image, eq::sys::ROM, 0);
    if (c->c) {
        native::hit(invalid);
        native::push_regs(c, {A1, A2});
        c->r[A1] = gsp_ld(c, c->r[SP] + 128, 1);
        c->r[A2] = native::mov(c, 2);
        return native::call_original(c, crowd.error, kAfterError);
    }
    native::hit(applied);
    gsp_st(c, object + D::ODXOFF, 0, rd_word(c, image + eq::sys::IANIOFFX));
    gsp_st(c, object + D::ODYOFF, 0, rd_word(c, image + eq::sys::IANIOFFY));
    gsp_st(c, object + D::OIMG, 1, image);
    gsp_st(c, object + D::OSIZE, 1, gsp_ld(c, image, 1));
    gsp_st(c, object + D::OSAG, 1, gsp_ld(c, image + eq::sys::ISAG, 1));
    // The image supplies bits 7..14. The object's flip bits and the two surrounding control bits survive.
    gsp_wr(c, object + D::OCTRL + 7, 8, gsp_rd(c, image + eq::sys::ICTRL + 7, 8));
    gsp_wr(c, object + D::OCTRL, 6, native::mov(c, c->r[A1]));
    c->fs[0] = 16;
    c->fe[0] = 1;
    return return_image(c);
}
} // namespace

bool register_crowd_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    crowd = {s("animate_back"), s("ANIBOBJ_B"), s("PRCSLP"), s("ERRORLOG")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("setup_back_anim"), setup_animation, "setup_back_anim"}, {kSetupFrame, setup_frame, "setup_back_anim: frame ready"},
        {s("ANIM_CROWD"), next_tick, "ANIM_CROWD"}, {kWake, advance_animation, "ANIM_CROWD: wake"},
        {kFrame, frame_ready, "ANIM_CROWD: frame ready"}, {kAfterImage, next_tick, "ANIM_CROWD: image applied"},
        {s("EXIT_ANIM_CROWD"), end_animation, "EXIT_ANIM_CROWD"}, {crowd.image, apply_image, "ANIBOBJ_B"},
        {kAfterError, restore_after_error, "ANIBOBJ_B: error logged"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
