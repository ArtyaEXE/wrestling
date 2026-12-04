#pragma once
#include "game/mproc.h"

namespace wwf::game {
enum class FlashLevel { normal, high };
enum class ArenaWake { wait, check, series_start, series_tick, match_flash, ladder_flash, crowd_wait, crowd_show };
enum class FlashTrack { match_or_ladder, crowd };
enum class CrowdFrame { waiting, image, ended, fault };

bool spawn_arena_flashes(gsp_t *c, ProcessTask &task, FlashLevel level, unsigned caller_slots);
bool spawn_crowd_flash(gsp_t *c, ProcessTask task, uint32_t sprite);
int run_arena_effect(gsp_t *c, ProcessTask task, ArenaWake phase);
int tick_arena_track(gsp_t *c, ProcessTask task, FlashTrack track);
int finish_arena_track(gsp_t *c, ProcessTask task, FlashTrack track);
std::optional<int> resume_original_arena_track(gsp_t *c, uint32_t parent);
std::optional<int> resume_flash_parent(gsp_t *c, uint32_t parent);
bool register_arena_flashes(const SymbolLookup &sym, std::string &error);
bool change_crowd_sprite(gsp_t *c, uint32_t sprite, uint32_t image);
void publish_flash_context(gsp_t *c, uint32_t track, std::optional<uint32_t> depth_or_sound = std::nullopt);
CrowdFrame step_crowd_script(gsp_t *c, uint32_t data);

namespace arena_effects {
struct Arena {
    uint32_t flag, reduce, top, status, opponents, series, flash, sleep, die;
    uint32_t series_wake, camera_check_wake, camera_cooldown_wake;
};
struct Camera {
    uint32_t left, state, image, first, second;
    uint32_t process, script, wake, discard, repeat;
};
extern Arena arena;
extern Camera camera;
extern native::Probe normal, high, skip, tick, spawned, check_height, request_high, stop_checking;
extern native::Probe game_flash, ladder_flash, shifted, above_view, shutter, watcher, crowd_flash;
}
}
