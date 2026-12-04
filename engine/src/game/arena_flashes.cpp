// Camera flash requests, their tasks and the foreground animation tracks.
#include "game/arena_effects.h"
#include "game/crowd_tracks.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace arena_effects {
Arena arena;
Camera camera;
native::Probe normal("START_FLASHES: normal"), high("START_HI_FLASHES: high"),
    skip("SET_GAME_FLASHES: gated"), tick("SET_GAME_FLASHES2: a tick"), spawned("SET_GAME_FLASHES2: a flash"),
    check_height("maybe_do_flashes: a check"), request_high("maybe_do_flashes: high camera"),
    stop_checking("maybe_do_flashes: reduced effects"), game_flash("RANDOM_GAME_FLASHES"), ladder_flash("RANDOM_FLASHES"),
    shifted("RANDOM_GAME_FLASHES: shifted off the middle"), above_view("RANDOM_GAME_FLASHES: off the top: none"),
    shutter("RANDOM_GAME_FLASHES: a sound"), watcher("DO_FLASH: a crowd flash"), crowd_flash("DO_CROWD_FLASH: a flash");
}

namespace {
using namespace arena_effects;
using native::hit;
namespace G = eq::game;
namespace M = eq::mproc;
namespace D = eq::display;
constexpr uint32_t track_time = 32, track_image = 48, end_flash = 0x8002;

uint32_t word(gsp_t *c, uint32_t address) { return gsp_rd(c, address, 16); }
uint32_t signed_word(gsp_t *c, uint32_t address) { return uint32_t(static_cast<int16_t>(word(c, address))); }

bool spawn_effect(gsp_t *c, const ProcessTask &task, uint32_t id, uint32_t wake, unsigned caller_slots)
{
    if (spawn_process(c, task.slot, id, wake, task.locals)) return true;
    return create_child_with_diagnostics(c, task.slot, id, wake, task.locals, caller_slots).has_value();
}

int sleep_effect(gsp_t *c, const ProcessTask &task, uint32_t ticks, uint32_t wake)
{
    return sleep_task(c, arena.sleep, ticks, wake, task.locals);
}

int finish_series(gsp_t *c)
{
    wr_word(c, arena.flag, 0);
    return die(c, arena.die);
}

int flash_tick(gsp_t *c, const ProcessTask &task)
{
    hit(tick);
    if (task.locals.a9 == 1000 || (word(c, eq::gsp::HCOUNT) & 1u)) {
        hit(spawned);
        if (!spawn_effect(c, task, 0, arena.flash, 0)) return 1;
    }
    return sleep_effect(c, task, 2, arena.series_wake);
}

int wait_for_crowd_flash(gsp_t *c, const ProcessTask &task)
{
    hit(crowd_flash);
    const auto y = task.locals.a8 + D::OYPOS;
    wr_word(c, y, word(c, y) - 250);
    return sleep_effect(c, task, draw_zero_to(c, 80) + 1, camera.wake);
}

void hand_off_to_crowd_callback(gsp_t *c, WalkCarryover &walk)
{
    restore_legacy_walk_operands(c, walk);
    walk = {};
}

CrowdFrame next_flash_frame(gsp_t *c, uint32_t data, WalkCarryover &walk)
{
    const auto remaining = signed_word(c, data + track_time) - 1;
    if (remaining) {
        wr_word(c, data + track_time, remaining);
        return CrowdFrame::waiting;
    }
    const auto cursor = rd_long(c, data);
    const auto duration = word(c, cursor);
    if (duration == end_flash) return CrowdFrame::ended;
    if (duration & 0x8000) {
        // A custom command may inspect and update the original callback inputs.
        hand_off_to_crowd_callback(c, walk);
        return step_crowd_script(c, data);
    }

    wr_word(c, data + track_time, duration);
    wr_long(c, data + track_image, rd_long(c, cursor + 16));
    wr_long(c, data, cursor + 48);
    return CrowdFrame::image;
}

bool update_flash_sprite(gsp_t *c, uint32_t sprite, uint32_t image, WalkCarryover &walk)
{
    if (image < eq::sys::ROM) hand_off_to_crowd_callback(c, walk);
    return change_crowd_sprite(c, sprite, image);
}

int start_flash_track(gsp_t *c, ProcessTask &task, uint32_t script, FlashTrack track, WalkCarryover &walk)
{
    const auto data = task.slot + M::PDATA;
    walk.facing = data;
    wr_long(c, data, script);
    wr_word(c, data + track_time, 1);
    if (next_flash_frame(c, data, walk) == CrowdFrame::fault ||
        !update_flash_sprite(c, task.locals.a8, rd_long(c, data + track_image), walk)) return 1;
    if (track == FlashTrack::crowd) {
        const auto y = task.locals.a8 + D::OYPOS;
        wr_word(c, y, word(c, y) + 250);
    }
    return sleep_effect(c, task, 1, track == FlashTrack::crowd ? camera.repeat : camera.discard);
}

int camera_flash(gsp_t *c, ProcessTask &task, bool in_match, WalkCarryover &walk)
{
    hit(in_match ? game_flash : ladder_flash);
    const auto limit = in_match ? 30u - signed_word(c, arena.top + 16) : 200u;
    const auto y = draw_zero_to(c, limit);
    auto x = draw_zero_to(c, 400, 64); // The original saved y during the second draw.
    if (in_match) {
        const auto world_x = static_cast<int32_t>(signed_word(c, camera.left + 16) + x);
        if (world_x >= 1000 && world_x <= 1088) {
            hit(shifted);
            (void)word(c, eq::gsp::HCOUNT);
            x -= 88;
        }
    }
    if (static_cast<int32_t>(y) < 0) {
        hit(above_view);
        return die(c, arena.die);
    }
    constexpr uint32_t flash_depth = 89;
    const auto sprite = create_foreground_sprite(c, task.slot,
        {camera.image, eq::sys::DMAWNZ, 0, rd_long(c, camera.left) + (x << 16),
         rd_long(c, arena.top) + (y << 16), flash_depth, 0, 0});
    if (!sprite) return 1;
    task.locals.a8 = *sprite;
    walk = {flash_depth, task.slot + M::PDATA};
    if (word(c, camera.state) != G::INGAME && roll_chance(c, 500)) {
        hit(shutter);
        const auto sound = 0x4a + draw_zero_to(c, 2);
        walk.movement = sound;
        if (!play_task_sound(c, sound)) return 1;
    }
    const auto script = word(c, eq::gsp::HCOUNT) & 1u ? camera.second : camera.first;
    return start_flash_track(c, task, script, FlashTrack::match_or_ladder, walk);
}
}

bool spawn_arena_flashes(gsp_t *c, ProcessTask &task, FlashLevel level, unsigned caller_slots)
{
    const bool raised = level == FlashLevel::high;
    if (word(c, arena.flag) || word(c, arena.reduce)) return true;
    if (!raised && static_cast<int32_t>(rd_long(c, arena.top)) > 0x19c000) return true;
    hit(raised ? high : normal);
    task.locals.a8 = raised ? 40 : 18;
    task.locals.a9 = raised ? 1000 : 500;
    if (!spawn_effect(c, task, G::FLASH_PID, arena.series, caller_slots)) return false;
    wr_word(c, arena.flag, 1);
    return true;
}

bool spawn_crowd_flash(gsp_t *c, ProcessTask task, uint32_t sprite)
{
    if (word(c, arena.reduce) || word(c, camera.state) != G::INPREGAME2) return true;
    hit(watcher);
    task.locals.a8 = sprite;
    return spawn_effect(c, task, 0, camera.process, 4);
}

int run_arena_effect(gsp_t *c, ProcessTask task, ArenaWake phase, WalkCarryover &walk)
{
    switch (phase) {
    case ArenaWake::wait: return sleep_effect(c, task, 5, arena.camera_check_wake);
    case ArenaWake::check:
        hit(check_height);
        if (word(c, arena.reduce)) {
            hit(stop_checking);
            return die(c, arena.die);
        }
        if (static_cast<int32_t>(rd_long(c, arena.top)) > -(105 << 16))
            return sleep_effect(c, task, 5, arena.camera_check_wake);
        hit(request_high);
        if (!spawn_arena_flashes(c, task, FlashLevel::high, 1)) return 1;
        return sleep_effect(c, task, 30, arena.camera_cooldown_wake);
    case ArenaWake::series_start:
        if (word(c, arena.status) != 3 && static_cast<int16_t>(word(c, arena.opponents)) >= 2) {
            hit(skip);
            return finish_series(c);
        }
        return roll_chance(c, task.locals.a9) ? flash_tick(c, task) : finish_series(c);
    case ArenaWake::series_tick:
        return --task.locals.a8 ? flash_tick(c, task) : finish_series(c);
    case ArenaWake::match_flash: return camera_flash(c, task, true, walk);
    case ArenaWake::ladder_flash: return camera_flash(c, task, false, walk);
    case ArenaWake::crowd_wait: return wait_for_crowd_flash(c, task);
    case ArenaWake::crowd_show: return start_flash_track(c, task, camera.script, FlashTrack::crowd, walk);
    }
    return 1;
}

int finish_arena_track(gsp_t *c, ProcessTask task, FlashTrack track)
{
    if (track == FlashTrack::crowd) return wait_for_crowd_flash(c, task);
    if (!remove_foreground_object(c, task.locals.a8)) return 1;
    return die(c, arena.die);
}

int tick_arena_track(gsp_t *c, ProcessTask task, FlashTrack track, WalkCarryover &walk)
{
    static native::Probe direct("arena flash: resumed sprite track");
    hit(direct);
    const auto data = task.slot + M::PDATA;
    walk.facing = data;
    const auto next = next_flash_frame(c, data, walk);
    if (next == CrowdFrame::ended) return finish_arena_track(c, task, track);
    if (next == CrowdFrame::fault) return 1;
    if (next == CrowdFrame::image) {
        task.locals.a10 = rd_long(c, data + track_image);
        if (!update_flash_sprite(c, task.locals.a8, task.locals.a10, walk)) return 1;
    }
    return sleep_effect(c, task, 1, track == FlashTrack::crowd ? camera.repeat : camera.discard);
}

void bind_arena_flashes(const Symbols &s)
{
    bind_random(s);
    bind_sound_effects(s);
    bind_process_lists(s);
    bind_object_lists(s);
    camera = {s("WORLDTLX"), s("GAMSTATE"), s("flash1"), s("FLASH_TYPE_1"), s("FLASH_TYPE_2"),
        s("DO_CROWD_FLASH"), s("CROWD_FLASH_ANIM"), s("PROGRESS::DO_CROWD_FLASH.wake"),
        s("dont_bother") - 48, s("ANIM_CROWD") - 48};
    if (camera.discard != s("__blk318#1") + 144 || camera.repeat != camera.wake + 288) {
        s.error = "PROGRESS: flash process return moved";
        return;
    }
    arena = {s("FLASH_FLAG"), s("reduce_bog"), s("WORLDTLY"), s("PSTATUS"), s("NUM_OPPS"), s("SET_GAME_FLASHES"),
        s("RANDOM_GAME_FLASHES"), s("PRCSLP"), s("SUCIDE"), s("PROGRESS::NO_CREATE_RANDOM_G.wake"),
        s("WRESTLE2::__blk463.top.wake1"), s("WRESTLE2::__blk463.top.wake2")};
}
} // namespace wwf::game
