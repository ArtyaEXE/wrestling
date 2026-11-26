// PROGRESS.ASM: stepping arena and crowd animations and updating their display objects.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kScriptTime = 32, kScriptFrame = 48;
constexpr uint32_t kSetupFrame = 0xff9b12c0u, kAfterError = 0xff9b1b40u;
struct { uint32_t animate, image, sleep, wake, error; } crowd;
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
    return sleep(c, crowd.sleep, 1, crowd.wake);
}

int end_animation(gsp_t *c)
{
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = crowd.image; // GETPC after RETP.
    return resume_flash_parent(c, parent);
}

int advance_animation(gsp_t *c)
{
    native::hit(tick);
    c->r[A4] = c->r[A13] + eq::mproc::PDATA;
    if (!call(c, crowd.animate)) return 1; // TODO(crowd): call -> C++
    if (c->n) {
        native::hit(end);
        return end_animation(c);
    }
    if (c->z) {
        native::hit(frame);
        c->r[A10] = c->r[A0] = rd_long(c, c->r[A4] + kScriptFrame);
        if (!call(c, crowd.image)) return 1; // TODO(crowd_animation): call -> C++
    }
    return next_tick(c);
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
// The three spectators use the same sequence with different animation tables in PROGRESS.ASM.
struct Spectator {
    const char *name;
    uint32_t start, worker, restore, first_script, second_script;
};
Spectator spectators[3];
struct { uint32_t state, getprc, random, counter, setup, animate; } audience;
constexpr uint32_t kAfterRandom = 0x50, kAfterWait = 0x90, kAfterSetup = 0x160, kAfterAnimation = 0x1d0;
native::Probe spectator_start("DO_*_CROWD: a crowd mover"), spectator_change("DO_*_CROWD_MOVE: a move");

int restore_spectator(gsp_t *c)
{
    native::pop_regs(c, {A8, A7, A1, A0});
    return returns(c);
}

template<unsigned Index>
int start_spectator(gsp_t *c)
{
    const auto &actor = spectators[Index];
    native::push_regs(c, {A0, A1, A7, A8});
    c->r[A8] = rd_word(c, audience.state);
    if (gsp_sub(c, c->r[A8], eq::game::INPREGAME2, 0)) return restore_spectator(c);
    native::hit(spectator_start);
    c->r[A8] = c->r[A0];
    c->r[A1] = 0;
    c->r[A7] = native::mov(c, actor.worker);
    return native::call_original(c, audience.getprc, actor.restore);
}

template<unsigned Index>
int wait_spectator(gsp_t *c)
{
    c->r[A0] = native::mov(c, 80);
    return native::call_original(c, audience.random, spectators[Index].worker + kAfterRandom);
}

template<unsigned Index>
int spectator_delay(gsp_t *c)
{
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    return sleep(c, crowd.sleep, c->r[A0], spectators[Index].worker + kAfterWait);
}

template<unsigned Index>
int select_spectator_animation(gsp_t *c)
{
    const auto &actor = spectators[Index];
    native::hit(spectator_change);
    c->r[A1] = actor.first_script;
    c->r[A0] = gsp_srl(c, native::mov_ld(c, audience.counter, 0), 1);
    if (c->c) c->r[A1] = native::mov(c, actor.second_script);
    return native::call_original(c, audience.setup, actor.worker + kAfterSetup);
}

template<unsigned Index>
int play_spectator_animation(gsp_t *c)
{
    const auto resume = spectators[Index].worker + kAfterAnimation;
    c->r[A7] = gsp_add(c, resume - 0x60u, 0x60u, 0);
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, c->r[A7]);
    c->pc = audience.animate;
    return 1;
}

template<unsigned Index>
bool register_spectator(std::string &error)
{
    const auto &actor = spectators[Index];
    const std::pair<uint32_t, gsp_native_fn> steps[] = {
        {actor.start, start_spectator<Index>}, {actor.restore, restore_spectator},
        {actor.worker, wait_spectator<Index>}, {actor.worker + kAfterRandom, spectator_delay<Index>},
        {actor.worker + kAfterWait, select_spectator_animation<Index>},
        {actor.worker + kAfterSetup, play_spectator_animation<Index>}, {actor.worker + kAfterAnimation, wait_spectator<Index>}
    };
    for (const auto &[addr, fn] : steps) {
        if (!gsp_native_register(addr, 1, fn, actor.name)) {
            error = std::string("cannot register ") + actor.name;
            return false;
        }
    }
    return true;
}

} // namespace

int start_crowd_animation(gsp_t *c, uint32_t parent)
{
    c->r[A7] = parent;
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], parent);
    return next_tick(c);
}

bool register_crowd_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    audience = {s("GAMSTATE"), s("GETPRC"), s("RNDRNG0"), s("dirqcnt"), s("setup_back_anim"), s("ANIM_CROWD")};
    // TODO(anim_crowd): JSRP -> C++
    spectators[0] = {"DO_JASON_CROWD", s("DO_JASON_CROWD"), s("DO_JASON_CROWD_MOVE"),
                     s("JASON_NO_DO_THIS"), s("JASON_CROWD_ANIM1"), s("JASON_CROWD_ANIM2")};
    // TODO(anim_crowd): JSRP -> C++
    spectators[1] = {"DO_TONY_CROWD", s("DO_TONY_CROWD"), s("DO_TONY_CROWD_MOVE"),
                     s("TONY_NO_DO_THIS"), s("TONY_CROWD_ANIM1"), s("TONY_CROWD_ANIM2")};
    // TODO(anim_crowd): JSRP -> C++
    spectators[2] = {"DO_VOGEL_CROWD", s("DO_VOGEL_CROWD"), s("DO_VOGEL_CROWD_MOVE"),
                     s("VOGEL_NO_DO_THIS"), s("VOGEL_CROWD_ANIM1"), s("VOGEL_CROWD_ANIM2")};
    crowd = {s("animate_back"), s("ANIBOBJ_B"), s("PRCSLP"), s("PROGRESS::ANIM_CROWD.wake"), s("ERRORLOG")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("setup_back_anim"), setup_animation, "setup_back_anim"}, {kSetupFrame, setup_frame, "setup_back_anim: frame ready"},
        {s("ANIM_CROWD"), next_tick, "ANIM_CROWD"}, {crowd.wake, advance_animation, "ANIM_CROWD: wake"},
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
    return register_spectator<0>(error) && register_spectator<1>(error) && register_spectator<2>(error);
}
} // namespace wwf::game
