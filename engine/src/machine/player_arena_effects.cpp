#include "game/arena_effects.h"
#include "game/crowd_tracks.h"
#include "game/particles.h"
#include "game/screen_shake.h"

namespace wwf::game {
namespace {
using namespace arena_effects;

template<bool Starting> int run_shake(gsp_t *c)
{
    const auto task = read_process_task(c);
    const auto next = tick_screen_shake(c, Starting, task.locals);
    const auto &shake = shake_state::shake;
    return next ? sleep_task(c, shake.sleep, 1, shake.wake, *next) : die(c, shake.die);
}

template<ArenaWake Wake> int run_flash(gsp_t *c)
{
    WalkCarryover walk;
    const auto result = run_arena_effect(c, read_process_task(c), Wake, walk);
    return finish_task_walk_carryover(c, result, walk);
}

int run_track(gsp_t *c, FlashTrack track)
{
    WalkCarryover walk;
    const auto result = tick_arena_track(c, read_process_task(c), track, walk);
    return finish_task_walk_carryover(c, result, walk);
}

template<FlashTrack Track> int run_track(gsp_t *c) { return run_track(c, Track); }
template<bool Start> int run_eye(gsp_t *c) { return run_eye_particle(c, read_process_task(c), Start); }

std::optional<FlashTrack> flash_track(uint32_t parent)
{
    if (parent == camera.discard) return FlashTrack::match_or_ladder;
    if (parent == camera.repeat) return FlashTrack::crowd;
    return std::nullopt;
}
}

bool start_screen_shake(gsp_t *c)
{
    const auto task = read_process_task(c);
    return spawn_screen_shake(c, task.slot, task.locals.a10, task.locals);
}

bool start_arena_flashes(gsp_t *c)
{
    auto task = read_process_task(c);
    const bool ok = spawn_arena_flashes(c, task, FlashLevel::normal, 0);
    publish_process_locals(c, task.locals);
    return ok;
}

bool attach_crowd_flash(gsp_t *c, uint32_t sprite) { return spawn_crowd_flash(c, read_process_task(c), sprite); }

bool scatter_eyes(gsp_t *c) { return spawn_eye_particles(c, read_process_task(c), 0); }

std::optional<bool> try_player_eye_particles(gsp_t *c, uint32_t target, uint32_t owner, uint32_t track, unsigned caller_slots)
{
    if (target != eye_particles::eyes.entry) return std::nullopt;
    auto locals = current_process_locals(c);
    locals.a10 = track;
    // ANI_CODE originally saved the track and pushed the callback return.
    return spawn_eye_particles(c, {owner, locals}, caller_slots + 2);
}

std::optional<int> resume_original_arena_track(gsp_t *c, uint32_t parent)
{
    const auto track = flash_track(parent);
    if (!track) return std::nullopt;
    static native::Probe restored("arena flash: restored original track");
    native::hit(restored);
    return run_track(c, *track);
}

std::optional<int> resume_flash_parent(gsp_t *c, uint32_t parent)
{
    const auto track = flash_track(parent);
    if (!track) return std::nullopt;
    return finish_arena_track(c, read_process_task(c), *track);
}

bool register_screen_shake(const SymbolLookup &sym, std::string &error)
{
    bind_screen_shake({sym, error});
    const auto &shake = shake_state::shake;
    if (!error.empty()) return false;
    if (gsp_native_register_entry(shake.child, run_shake<true>, "shaker") &&
        gsp_native_register_entry(shake.wake, run_shake<false>, "shaker: wake")) return true;
    error = "cannot register screen shake";
    return false;
}

bool register_particle_eyes(const SymbolLookup &sym, std::string &error)
{
    bind_eye_particles({sym, error});
    const auto &eyes = eye_particles::eyes;
    if (!error.empty()) return false;
    if (gsp_native_register_entry(eyes.child, run_eye<true>, "CREATE_EYES") &&
        gsp_native_register_entry(eyes.wake, run_eye<false>, "CREATE_EYES wake")) return true;
    error = "cannot register eye particle tasks";
    return false;
}

bool register_arena_flashes(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_arena_flashes(s);
    const auto watcher = s("maybe_do_flashes");
    const auto ladder_flash = s("RANDOM_FLASHES");
    if (!error.empty()) return false;
    if (gsp_native_register_entry(watcher, run_flash<ArenaWake::wait>, "maybe_do_flashes") &&
        gsp_native_register_entry(arena.camera_check_wake, run_flash<ArenaWake::check>, "maybe_do_flashes: check") &&
        gsp_native_register_entry(arena.camera_cooldown_wake, run_flash<ArenaWake::wait>, "maybe_do_flashes: cooldown") &&
        gsp_native_register_entry(camera.process, run_flash<ArenaWake::crowd_wait>, "DO_CROWD_FLASH") &&
        gsp_native_register_entry(camera.wake, run_flash<ArenaWake::crowd_show>, "DO_CROWD_FLASH: wake") &&
        gsp_native_register_entry(arena.flash, run_flash<ArenaWake::match_flash>, "RANDOM_GAME_FLASHES") &&
        gsp_native_register_entry(ladder_flash, run_flash<ArenaWake::ladder_flash>, "RANDOM_FLASHES") &&
        gsp_native_register_entry(arena.series, run_flash<ArenaWake::series_start>, "SET_GAME_FLASHES") &&
        gsp_native_register_entry(arena.series_wake, run_flash<ArenaWake::series_tick>, "SET_GAME_FLASHES2: wake") &&
        gsp_native_register_entry(camera.discard, run_track<FlashTrack::match_or_ladder>, "camera flash: sprite track") &&
        gsp_native_register_entry(camera.repeat, run_track<FlashTrack::crowd>, "crowd flash: sprite track")) return true;
    error = "cannot register arena flash tasks";
    return false;
}
} // namespace wwf::game
