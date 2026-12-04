#pragma once

#include "game/mproc.h"

namespace wwf::game {
namespace screen_dissolve {
struct Addresses {
    uint32_t tables, syscopy, display, child, suicide, sleep;
    uint32_t shuffle_a, shuffle_b, blank, begin, draw_a, draw_b, finish, child_wake;
};
inline Addresses dissolve;
inline constexpr unsigned kTableEntries = 1280;
inline constexpr unsigned kBatchEntries = 256;
inline constexpr unsigned kSecondTable = kTableEntries * 32;
inline native::Probe shuffled("RANDOMIZE_TABLES: a swap"),
                     initialized("pixel dissolve: initialize both tables"),
                     copied("COPY_ARRAY: 256 rows"), copy_tick("next_copy: a tick"),
                     strip("DO_NEXT_BLOCK: a block");

inline void bind(const Symbols &s)
{
    dissolve = {s("ARRAYS"), s("SYSCOPY"), s("DISPLAYON"), s("DISPLAY_ARRAY"), s("SUCIDE"), s("PRCSLP"),
                s("SCREEN::BLOW_0_TO_1.wake1"), s("SCREEN::BLOW_0_TO_1.wake2"), s("SCREEN::BLOW_0_TO_1.wake3"),
                s("SCREEN::BLOW_0_TO_1.wake4"), s("SCREEN::DO_NEXT_BLOCK.wake1"), s("SCREEN::DO_NEXT_BLOCK.wake2"),
                s("SCREEN::DO_NEXT_BLOCK.wake3"), s("SCREEN::next_copy.wake")};
}
} // namespace screen_dissolve

namespace screen_scale {
struct Addresses {
    uint32_t halt, dtype, gndstat, scale, init_code, draw_code, dcode, sky, prcslp, wake, syscopy;
};
inline Addresses scale;
inline native::Probe start("scrn_scaleout"), finished("scrn_scaleout: scaled out");

inline void bind(const Symbols &s)
{
    scale = {s("HALT"), s("dtype"), s("gndstat"), s("scrnscl"), s("__blk271#initcode"), s("scrn_scale"),
             s("dcode_p"), s("IRQSKYE"), s("PRCSLP"), s("DISPLAY::__blk271.lp.wake"), s("SYSCOPY")};
}
} // namespace screen_scale

bool register_pixel_dissolve(const Symbols &);
} // namespace wwf::game
