// PROGRESS.ASM: stepping arena and crowd animations and updating their display objects.
#include "game/animation_legacy.h"
#include "game/arena_effects.h"
#include "game/sound_effects.h"
#include "game/mproc.h"
#include "game/crowd_tracks.h"
#include "game/palette.h"
#include "machine/machine.h"
#include "xlat/crowd_animation.inc"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/state_access.h"
#include "game/execution.h"

namespace wwf::game {
namespace {
constexpr uint32_t kScriptTime = 32, kScriptFrame = 48;
struct { uint32_t image, sleep, wake, error; } crowd;
struct { uint32_t palette, script, wake, sound_wake, die; } combo;
native::Probe flash_again("FLASH_COMBO: restart animation"), flash_pause("FLASH_COMBO: pause between flashes"),
              combo_sound("DO_COMBO_SOUND: delayed sound");
native::Probe tick("ANIM_CROWD: a tick"), frame("ANIM_CROWD: a new frame"),
    end("ANIM_CROWD: the end"), applied("ANIBOBJ_B: image"), invalid("ANIBOBJ_B: invalid image"),
    resumed("ANIM_CROWD: typed task continuation"), imported("ANIM_CROWD: imported board continuation");

bool apply_image(gsp_t *c);
int complete_animation(gsp_t *c, CrowdContinuation next);

int next_tick(gsp_t *c)
{
    return sleep(c, crowd.sleep, 1, crowd.wake);
}

ProcessSlot *crowd_task(gsp_t *c)
{
    return translated_modules() ? nullptr : process_slot(c, c->r[A13]);
}

bool crowd_argument(CrowdExit exit)
{
    return exit == CrowdExit::pin_flash || exit == CrowdExit::second_wind ||
           exit == CrowdExit::timeout_banner || exit == CrowdExit::disqual_banner;
}

bool board_stack_contains(uint32_t stack, unsigned words)
{
    return !(stack & 31) && stack >= machine::kRamBase && stack <= machine::kRamEnd - words * 32;
}

std::optional<CrowdContinuation> read_board_return(gsp_t *c, uint32_t address)
{
    for (const auto &entry : animation_abi::crowd_returns) {
        if (entry.address != address) continue;
        if (crowd_argument(entry.exit) && !board_stack_contains(c->r[A12], 2)) return std::nullopt;
        const auto argument = crowd_argument(entry.exit) ? std::optional{rd_long(c, c->r[A12] + 32)} : std::nullopt;
        return CrowdContinuation{entry.exit, argument};
    }
    return std::nullopt;
}

int advance_animation(gsp_t *c)
{
    auto *task = crowd_task(c);
    std::optional<CrowdContinuation> pending;
    uint32_t board_parent = 0;
    if (task && task->crowd_continuation) {
        pending = task->crowd_continuation;
        native::hit(resumed);
    } else {
        if (task && !board_stack_contains(c->r[A12], 1)) return resume_unknown_crowd_parent(c, c->r[A12]);
        board_parent = rd_long(c, c->r[A12]);
        if (const auto restored = resume_original_arena_track(c, board_parent)) {
            c->r[A12] += 32;
            return *restored;
        }
        pending = read_board_return(c, board_parent);
        if (task) {
            if (!pending) return resume_unknown_crowd_parent(c, board_parent);
            task->crowd_continuation = pending;
            native::hit(imported);
        }
    }
    native::hit(tick);
    const auto track = c->r[A13] + eq::mproc::PDATA;
    const auto result = step_crowd_script(c, track);
    if (result == CrowdFrame::fault) return 1;
    if (result == CrowdFrame::ended) {
        native::hit(end);
        c->r[A12] += 32;
        c->r[A7] = crowd.image;
        if (task) task->crowd_continuation.reset();
        return pending ? complete_animation(c, *pending) : resume_unknown_crowd_parent(c, board_parent);
    }
    if (result == CrowdFrame::image) {
        native::hit(frame);
        c->r[A10] = c->r[A0] = rd_long(c, track + kScriptFrame);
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
    if (image < eq::sys::ROM) {
        native::hit(invalid);
        const auto a2 = c->r[A2], a3 = c->r[A3], a4 = c->r[A4], a5 = c->r[A5];
        // CALLERR reads saved A3 at SP + 128 after saving six registers.
        GSP_NZ(c, 2);
        c->v = 0;
        if (!invoke_error_log(c, crowd.error, a3, 2, 7)) return false;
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
    write_raw(c, object + D::OCTRL + 7, 8, read_raw(c, image + eq::sys::ICTRL + 7, 8));
    write_raw(c, object + D::OCTRL, 6, control);
    GSP_NZ(c, control);
    c->v = 0;
    c->fs[0] = 16;
    c->fe[0] = 1;
    return true;
}

struct Spectator {
    const char *name;
    uint32_t start, worker, wake, script[2];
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
        for (int reg : {A0,A1,A7,A8}) push_word(c,r[reg]);
        r[A8] = r[A0];
        if (!create(c,0,actor.worker)) return false;
        for (int reg : {A8,A7,A1,A0}) r[reg] = pop_word(c);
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
    return start_crowd_animation(c, CrowdExit::combo_flash);
}

int start_combo_flash(gsp_t *c)
{
    auto &r = c->r;
    const auto color = load_palette_color(c, combo.palette);
    store_field(c, r[A8] + eq::display::OPAL, 0, color);
    r[A1] = rd_word(c,r[A8] + eq::display::OCTRL);
    set_result_flags(c,r[A1]);
    r[A1] &= ~eq::display::M_FLIPH;
    c->z = r[A1] == 0;
    store_field(c, r[A8] + eq::display::OCTRL, 0, r[A1]);
    return repeat_combo_flash(c);
}

int play_combo_sound(gsp_t *c)
{
    native::hit(combo_sound);
    c->r[A0] = 3;
    if (!call_cpp<play_sound_effect>(c)) return 1;
    return die(c, combo.die);
}

int complete_animation(gsp_t *c, CrowdContinuation pending)
{
    switch (pending.exit) {
    case CrowdExit::jason: return wait_spectator(c, spectators[0]);
    case CrowdExit::tony: return wait_spectator(c, spectators[1]);
    case CrowdExit::vogel: return wait_spectator(c, spectators[2]);
    case CrowdExit::combo_flash:
        native::hit(flash_pause);
        return sleep(c, crowd.sleep, 20, combo.wake);
    case CrowdExit::pin_flash:
        c->r[A12] += 32;
        return resume_pin_flash(c, *pending.argument);
    case CrowdExit::timeout_banner: return resume_banner(c, 0, *pending.argument);
    case CrowdExit::disqual_banner: return resume_banner(c, 1, *pending.argument);
    case CrowdExit::second_wind:
        if (auto *task = crowd_task(c))
            task->crowd_continuation = CrowdContinuation{CrowdExit::wind_pause, pending.argument};
        return resume_second_wind(c);
    case CrowdExit::icon_glow:
    case CrowdExit::icon_sparkle:
    case CrowdExit::perfect:
    case CrowdExit::double_bonus:
    case CrowdExit::back_flash:
    case CrowdExit::start_sparkle:
        return resume_lifebar_sparkle(c, pending.exit);
    case CrowdExit::score_shadow:
    case CrowdExit::prop:
        return die(c, combo.die);
    case CrowdExit::ladder_bit:
        return replay_ladder_flash(c);
    case CrowdExit::camera_flash:
        return resume_flash_parent(c, FlashTrack::match_or_ladder);
    case CrowdExit::crowd_flash:
        return resume_flash_parent(c, FlashTrack::crowd);
    case CrowdExit::wind_pause:
        return resume_unknown_crowd_parent(c, program_counter(c));
    }
    return resume_unknown_crowd_parent(c, program_counter(c));
}

template<unsigned Index> int choose_script(gsp_t *c)
{
    native::hit(spectator_change);
    const auto &actor = spectators[Index];
    const auto index = rd_word(c, audience.counter) & 1;
    { const Frame frame(c); if (!setup_crowd_animation(c, actor.script[index])) return 1; }
    constexpr CrowdExit exits[] = {CrowdExit::jason, CrowdExit::tony, CrowdExit::vogel};
    return start_crowd_animation(c, exits[Index]);
}

template<unsigned Index> bool register_spectator(std::string &error)
{
    const auto &actor = spectators[Index];
    if (!register_native(actor.start, 1, [](gsp_t *c){ return attach_spectator(c,spectators[Index]) ? returns(c) : 1; }, actor.name) ||
        !register_native_entry(actor.worker, [](gsp_t *c){ return wait_spectator(c, spectators[Index]); }, actor.name) ||
        !register_native_entry(actor.wake, choose_script<Index>, actor.name)) {
        error = std::string("cannot register ") + actor.name;
        return false;
    }
    return true;
}

} // namespace

CrowdFrame step_crowd_script(gsp_t *c, uint32_t data)
{
    CrowdTrackFrame frame;
    if (!advance_crowd_track(c, data, 1, &frame)) return CrowdFrame::fault;
    switch (frame) {
    case CrowdTrackFrame::ended: return CrowdFrame::ended;
    case CrowdTrackFrame::image: return CrowdFrame::image;
    case CrowdTrackFrame::waiting: break;
    }
    return CrowdFrame::waiting;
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
    wr_word(c, sprite + D::OFLAGS, read_raw(c, sprite + D::OFLAGS, 16) & ~D::M_BOBJ);
    wr_word(c, sprite + D::ODXOFF, read_raw(c, image + eq::sys::IANIOFFX, 16));
    wr_word(c, sprite + D::ODYOFF, read_raw(c, image + eq::sys::IANIOFFY, 16));
    wr_long(c, sprite + D::OIMG, image);
    wr_long(c, sprite + D::OSIZE, rd_long(c, image));
    wr_long(c, sprite + D::OSAG, rd_long(c, image + eq::sys::ISAG));
    write_raw(c, sprite + D::OCTRL + 7, 8, read_raw(c, image + eq::sys::ICTRL + 7, 8));
    return true;
}

bool setup_crowd_animation(gsp_t *c, uint32_t script)
{
    const auto track = c->r[A13] + eq::mproc::PDATA;
    wr_long(c, track, script);
    wr_word(c, track + kScriptTime, 1);
    c->r[A1] = 1;
    if (!advance_crowd_track(c, track)) return false;
    c->r[A0] = rd_long(c, track + kScriptFrame);
    return apply_image(c);
}

uint32_t legacy_crowd_return(CrowdExit exit)
{
    for (const auto &entry : animation_abi::crowd_returns)
        if (entry.exit == exit) return entry.address;
    return 0;
}

int start_crowd_animation(gsp_t *c, CrowdExit exit, std::optional<uint32_t> argument)
{
    const auto parent = legacy_crowd_return(exit);
    if (!parent || crowd_argument(exit) != argument.has_value()) return resume_unknown_crowd_parent(c, parent);
    auto *task = crowd_task(c);
    const auto stack = c->r[A12] - (argument ? 64u : 32u);
    if (task && !board_stack_contains(stack, argument ? 2 : 1)) return resume_unknown_crowd_parent(c, stack);
    c->r[A7] = gsp_add(c, parent - 0x60, 0x60, 0);
    c->r[A12] = stack;
    if (task) task->crowd_continuation = CrowdContinuation{exit, argument};
    else if (!write_board_crowd_return(c, stack, parent, argument)) return 1;
    return next_tick(c);
}

uint32_t take_wind_pause(gsp_t *c)
{
    if (auto *task = crowd_task(c); task && task->crowd_continuation &&
        task->crowd_continuation->exit == CrowdExit::wind_pause) {
        const auto count = *task->crowd_continuation->argument;
        task->crowd_continuation.reset();
        c->r[A12] += 32;
        return count;
    }
    return restore_process_word(c);
}

void bind_background_actors(const Symbols &s)
{
    bind_arena_flashes(s);
    map_flash = s("DO_FLASH");
    map_null = s("bak_null");
    audience = {s("GAMSTATE"), s("dirqcnt")};
    spectators[0] = {"DO_JASON_CROWD", s("DO_JASON_CROWD"), s("DO_JASON_CROWD_MOVE"),
                     s("PROGRESS::DO_JASON_CROWD_MOVE.wake"), {s("JASON_CROWD_ANIM1"), s("JASON_CROWD_ANIM2")}};
    spectators[1] = {"DO_TONY_CROWD", s("DO_TONY_CROWD"), s("DO_TONY_CROWD_MOVE"),
                     s("PROGRESS::DO_TONY_CROWD_MOVE.wake"), {s("TONY_CROWD_ANIM1"), s("TONY_CROWD_ANIM2")}};
    spectators[2] = {"DO_VOGEL_CROWD", s("DO_VOGEL_CROWD"), s("DO_VOGEL_CROWD_MOVE"),
                     s("PROGRESS::DO_VOGEL_CROWD_MOVE.wake"), {s("VOGEL_CROWD_ANIM1"), s("VOGEL_CROWD_ANIM2")}};
}

bool attach_background_actor(gsp_t *c, uint32_t callback)
{
    if (callback == map_null) return true;
    if (callback == map_flash) return attach_crowd_flash(c, c->r[A0]);
    for (const auto &actor : spectators)
        if (callback == actor.start) return attach_spectator(c,actor);
    return defer_background_actor(c, callback);
}

bool register_crowd_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_crowd_tracks(s);
    bind_sound_effects(s);
    bind_process_lists(s);
    bind_palette_allocation(s);
    combo = {s("COMBO_P"), s("COMBO_FLASH_ANIM"),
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
    if (!register_native_entry(crowd.wake, advance_animation, "ANIM_CROWD: wake")) {
        error = "cannot register crowd animation wake";
        return false;
    }
    for (const auto &[addr, fn, name] : entries) {
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return register_spectator<0>(error) && register_spectator<1>(error) && register_spectator<2>(error);
}
} // namespace wwf::game
