#pragma once

#include "game/game.h"

namespace wwf::game {
namespace dcs_logo {
struct ImageAddresses { uint32_t palette, page, pixels; };
inline ImageAddresses logo;
struct SceneAddresses {
    uint32_t entry, flip, sky, image, fade, display, loops, screen;
    uint32_t spin, fall, noop, stop, after, sleep, build_spin, hide, begin_poll, poll, build_fall, black, next_flash, wait;
    uint32_t world_x, world_y;
};
inline SceneAddresses scene;

inline constexpr unsigned kSourcePitch = 186 * 5;
inline constexpr unsigned kSpinRows = 44, kSpinColumns = 31, kSpinWords = 5;
inline constexpr unsigned kFallRows = 21, kFallColumns = 46, kFallWords = 7;

inline native::Probe packed("DCS logo: packed pixel pair"), first_rows("DCS logo: top two rows"),
    third_row("DCS logo: third row"),
    rotating_table("DCS logo: prepare rotating groups"), falling_table("DCS logo: prepare falling groups"),
    music("DCS logo: play opening sound"), early_exit("DCS logo: skip during rotation");
} // namespace dcs_logo

bool register_dcs_logo_task(const Symbols &s);
int begin_dcs_logo(gsp_t *c);
int finish_dcs_button_wait(gsp_t *c);
bool try_start_dcs_logo(gsp_t *c, uint32_t parent);
bool resume_attract_after_dcs_logo(gsp_t *c, uint32_t parent);
} // namespace wwf::game
