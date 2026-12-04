// PROGRESS.ASM: stepping arena and crowd animations and updating their display objects.
#include "game/lifebar.h"
#include "game/arena_effects.h"
#include "game/sound_effects.h"
#include "game/mproc.h"
#include "game/crowd_tracks.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
bool resume_pin_flash(gsp_t *c, uint32_t parent);
bool resume_banner(gsp_t *c, uint32_t parent);  // lifebar_messages.cpp
bool resume_lifebar_sparkle(gsp_t *c, uint32_t parent);  // lifebar_sparkles.cpp
namespace {
constexpr uint32_t kScriptTime = 32, kScriptFrame = 48;
struct { uint32_t image, sleep, wake, error; } crowd;
struct { uint32_t palette, script, after, wake, sound_wake, die; } combo;
native::Probe flash_again("FLASH_COMBO: restart animation"), flash_pause("FLASH_COMBO: pause between flashes"),
              combo_sound("DO_COMBO_SOUND: delayed sound");
native::Probe tick("ANIM_CROWD: a tick"), frame("ANIM_CROWD: a new frame"),
    end("ANIM_CROWD: the end"), applied("ANIBOBJ_B: image"), invalid("ANIBOBJ_B: invalid image");

bool apply_image(gsp_t *c);
int restart_spectator_or_flash(gsp_t *c, uint32_t parent);

int next_tick(gsp_t *c)
{
    return sleep(c, crowd.sleep, 1, crowd.wake);
}

int end_animation(gsp_t *c)
{
    const auto parent = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = crowd.image; // GETPC after RETP.
    return restart_spectator_or_flash(c, parent);
}

int advance_animation(gsp_t *c)
{
    if (const auto restored = resume_original_arena_track(c, rd_long(c, c->r[A12]))) {
        c->r[A12] += 32;
        return *restored;
    }
    native::hit(tick);
    c->r[A4] = c->r[A13] + eq::mproc::PDATA;
    if (!call_cpp<advance_crowd_track>(c)) return 1;
    if (c->n) {
        native::hit(end);
        return end_animation(c);
    }
    if (c->z) {
        native::hit(frame);
        c->r[A10] = c->r[A0] = rd_long(c, c->r[A4] + kScriptFrame);
        const Frame call_frame(c);
        if (!apply_image(c)) return 1;
    }
    return next_tick(c);
}

bool apply_image(gsp_t *c)
{
    namespace D = eq::display;
    const auto object = c->r[A8], image = c->r[A0];
    wr_word(c, object + D::OFLAGS, rd_word(c, object + D::OFLAGS) & ~D::M_BOBJ);
    const auto control = rd_word(c, object + D::OCTRL);
    c->r[A1] = control;
    gsp_sub(c, image, eq::sys::ROM, 0);
    if (c->c) {
        native::hit(invalid);
        const auto a2 = c->r[A2], a3 = c->r[A3], a4 = c->r[A4], a5 = c->r[A5];
        // CALLERR reads saved A3 at SP + 128 after saving six registers.
        GSP_NZ(c, 2);
        c->v = 0;
        if (!call(c, crowd.error, {{A1, a3}, {A2, 2}}, 7)) return false;
        c->r[A1] = control;
        c->r[A2] = a2;
        c->r[A3] = a3;
        c->r[A4] = a4;
        c->r[A5] = a5;
        return true;
    }
    native::hit(applied);
    wr_word(c, object + D::ODXOFF, rd_word(c, image + eq::sys::IANIOFFX));
    wr_word(c, object + D::ODYOFF, rd_word(c, image + eq::sys::IANIOFFY));
    wr_long(c, object + D::OIMG, image);
    wr_long(c, object + D::OSIZE, rd_long(c, image));
    wr_long(c, object + D::OSAG, rd_long(c, image + eq::sys::ISAG));
    gsp_wr(c, object + D::OCTRL + 7, 8, gsp_rd(c, image + eq::sys::ICTRL + 7, 8));
    gsp_wr(c, object + D::OCTRL, 6, control);
    GSP_NZ(c, control);
    c->v = 0;
    c->fs[0] = 16;
    c->fe[0] = 1;
    return true;
}

struct Spectator {
    const char *name;
    uint32_t start, worker, wake, script[2], parent;
};
Spectator spectators[3];
uint32_t map_flash, map_null;
struct { uint32_t state, counter; } audience;
native::Probe spectator_start("DO_*_CROWD: a crowd mover"), spectator_change("DO_*_CROWD_MOVE: a move");

bool attach_spectator(gsp_t *c, const Spectator &actor)
{
    if (!gsp_sub(c, rd_word(c, audience.state), eq::game::INPREGAME2, 0)) {
        native::hit(spectator_start);
        auto &r = c->r;
        for (int reg : {A0,A1,A7,A8}) gsp_push(c,r[reg]);
        r[A8] = r[A0];
        if (!create(c,0,actor.worker)) return false;
        for (int reg : {A8,A7,A1,A0}) r[reg] = gsp_pop(c);
    }
    return true;
}

int wait_spectator(gsp_t *c, const Spectator &actor)
{
    const auto delay = draw_zero_to(c, 80) + 1;
    return sleep(c, crowd.sleep, delay, actor.wake);
}

int repeat_combo_flash(gsp_t *c)
{
    native::hit(flash_again);
    c->r[A1] = combo.script;
    { const Frame frame(c); if (!setup_crowd_animation(c, combo.script)) return 1; }
    gsp_add(c, combo.after - 0x60, 0x60, 0); // JSRP leaves the flags from computing its return address.
    return start_crowd_animation(c, combo.after);
}

int start_combo_flash(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = combo.palette;
    if (!call_cpp<get_foreground_palette>(c)) return 1;
    gsp_st(c, r[A8] + eq::display::OPAL, 0, r[A0]);
    r[A1] = rd_word(c,r[A8] + eq::display::OCTRL);
    set_result_flags(c,r[A1]);
    r[A1] &= ~eq::display::M_FLIPH;
    c->z = r[A1] == 0;
    gsp_st(c, r[A8] + eq::display::OCTRL, 0, r[A1]);
    return repeat_combo_flash(c);
}

int play_combo_sound(gsp_t *c)
{
    native::hit(combo_sound);
    c->r[A0] = 3;
    if (!call_cpp<play_sound_effect>(c)) return 1;
    return die(c, combo.die);
}

int restart_spectator_or_flash(gsp_t *c, uint32_t parent)
{
    for (const auto &actor : spectators)
        if (actor.parent == parent) return wait_spectator(c, actor);
    if (parent == combo.after) {
        native::hit(flash_pause);
        return sleep(c, crowd.sleep, 20, combo.wake);
    }
    if (resume_second_wind(c, parent)) return 1;
    if (resume_pin_flash(c, parent)) return 1;
    if (resume_banner(c, parent)) return 1;
    if (resume_lifebar_sparkle(c, parent)) return 1;
    if (const auto flash = resume_flash_parent(c, parent)) return *flash;
    c->pc = parent;
    return 1;
}

template<unsigned Index> int choose_script(gsp_t *c)
{
    native::hit(spectator_change);
    const auto &actor = spectators[Index];
    const auto index = rd_word(c, audience.counter) & 1;
    { const Frame frame(c); if (!setup_crowd_animation(c, actor.script[index])) return 1; }
    return start_crowd_animation(c, actor.parent);
}

template<unsigned Index> bool register_spectator(std::string &error)
{
    const auto &actor = spectators[Index];
    if (!gsp_native_register(actor.start, 1, [](gsp_t *c){ return attach_spectator(c,spectators[Index]) ? returns(c) : 1; }, actor.name) ||
        !gsp_native_register_entry(actor.worker, [](gsp_t *c){ return wait_spectator(c, spectators[Index]); }, actor.name) ||
        !gsp_native_register_entry(actor.wake, choose_script<Index>, actor.name)) {
        error = std::string("cannot register ") + actor.name;
        return false;
    }
    return true;
}

} // namespace

CrowdFrame step_crowd_script(gsp_t *c, uint32_t data)
{
    if (!call_cpp<advance_crowd_track>(c, {{A4, data}})) return CrowdFrame::fault;
    if (c->n) return CrowdFrame::ended;
    return c->z ? CrowdFrame::image : CrowdFrame::waiting;
}

void publish_flash_context(gsp_t *c, uint32_t track, std::optional<uint32_t> depth_or_sound)
{
    // The original walk-speed rule can reuse A3 and A4 when the opponent is down.
    c->r[A4] = track;
    if (depth_or_sound) c->r[A3] = *depth_or_sound;
}

bool change_crowd_sprite(gsp_t *c, uint32_t sprite, uint32_t image)
{
    namespace D = eq::display;
    if (image < eq::sys::ROM) {
        const Frame frame(c);
        c->r[A8] = sprite;
        c->r[A0] = image;
        return apply_image(c);
    }
    native::hit(applied);
    wr_word(c, sprite + D::OFLAGS, gsp_rd(c, sprite + D::OFLAGS, 16) & ~D::M_BOBJ);
    wr_word(c, sprite + D::ODXOFF, gsp_rd(c, image + eq::sys::IANIOFFX, 16));
    wr_word(c, sprite + D::ODYOFF, gsp_rd(c, image + eq::sys::IANIOFFY, 16));
    wr_long(c, sprite + D::OIMG, image);
    wr_long(c, sprite + D::OSIZE, rd_long(c, image));
    wr_long(c, sprite + D::OSAG, rd_long(c, image + eq::sys::ISAG));
    gsp_wr(c, sprite + D::OCTRL + 7, 8, gsp_rd(c, image + eq::sys::ICTRL + 7, 8));
    return true;
}

bool setup_crowd_animation(gsp_t *c, uint32_t script)
{
    c->r[A4] = c->r[A13] + eq::mproc::PDATA;
    wr_long(c, c->r[A4], script);
    wr_word(c, c->r[A4] + kScriptTime, 1);
    if (!call_cpp<advance_crowd_track>(c, {{A1, 1}})) return false;
    c->r[A0] = rd_long(c, c->r[A4] + kScriptFrame);
    return apply_image(c);
}

int start_crowd_animation(gsp_t *c, uint32_t parent)
{
    c->r[A7] = parent;
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], parent);
    return next_tick(c);
}

void bind_background_actors(const Symbols &s)
{
    bind_arena_flashes(s);
    map_flash = s("DO_FLASH");
    map_null = s("bak_null");
    audience = {s("GAMSTATE"), s("dirqcnt")};
    spectators[0] = {"DO_JASON_CROWD", s("DO_JASON_CROWD"), s("DO_JASON_CROWD_MOVE"),
                     s("PROGRESS::DO_JASON_CROWD_MOVE.wake"), {s("JASON_CROWD_ANIM1"), s("JASON_CROWD_ANIM2")},
                     s("JASON_CROWD_SET") + 144};
    spectators[1] = {"DO_TONY_CROWD", s("DO_TONY_CROWD"), s("DO_TONY_CROWD_MOVE"),
                     s("PROGRESS::DO_TONY_CROWD_MOVE.wake"), {s("TONY_CROWD_ANIM1"), s("TONY_CROWD_ANIM2")},
                     s("TONY_CROWD_SET") + 144};
    spectators[2] = {"DO_VOGEL_CROWD", s("DO_VOGEL_CROWD"), s("DO_VOGEL_CROWD_MOVE"),
                     s("PROGRESS::DO_VOGEL_CROWD_MOVE.wake"), {s("VOGEL_CROWD_ANIM1"), s("VOGEL_CROWD_ANIM2")},
                     s("VOGEL_CROWD_SET") + 144};
    for (const auto &actor : spectators) {
        // Each JSRP returns to the JAUC immediately preceding the first animation table.
        if (actor.parent + 48 != actor.script[0]) s.error = std::string("unexpected JSRP layout in ") + actor.name;
    }
}

bool attach_background_actor(gsp_t *c, uint32_t callback)
{
    if (callback == map_null) return true;
    if (callback == map_flash) return attach_crowd_flash(c, c->r[A0]);
    for (const auto &actor : spectators)
        if (callback == actor.start) return attach_spectator(c,actor);
    return jump(c,callback);
}

bool register_crowd_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_crowd_tracks(s);
    bind_sound_effects(s);
    bind_process_lists(s);
    bind_palette_allocation(s);
    combo = {s("COMBO_P"), s("COMBO_FLASH_ANIM"), s("LIFEBAR::DO_COMBO_FLASH_AGAIN.after_anim_crowd"),
             s("LIFEBAR::DO_COMBO_FLASH_AGAIN.wake"), s("LIFEBAR::DO_COMBO_SOUND.wake"), s("SUCIDE")};
    bind_background_actors(s);
    crowd = {s("ANIBOBJ_B"), s("PRCSLP"), s("PROGRESS::ANIM_CROWD.wake"), s("ERRORLOG")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("FLASH_COMBO"), start_combo_flash, "FLASH_COMBO"}, {combo.wake, repeat_combo_flash, "FLASH_COMBO: wake"},
        {s("DO_COMBO_SOUND"), [](gsp_t *c){ return sleep(c, crowd.sleep, 25, combo.sound_wake); }, "DO_COMBO_SOUND"},
        {combo.sound_wake, play_combo_sound, "DO_COMBO_SOUND: wake"},
        {s("setup_back_anim"), [](gsp_t *c){ return setup_crowd_animation(c, c->r[A1]) ? returns(c) : 1; }, "setup_back_anim"},
        {s("ANIM_CROWD"), next_tick, "ANIM_CROWD"},
        {crowd.image, [](gsp_t *c){ return apply_image(c) ? returns(c) : 1; }, "ANIBOBJ_B"}
    };
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(crowd.wake, advance_animation, "ANIM_CROWD: wake")) {
        error = "cannot register crowd animation wake";
        return false;
    }
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return register_spectator<0>(error) && register_spectator<1>(error) && register_spectator<2>(error);
}
} // namespace wwf::game
