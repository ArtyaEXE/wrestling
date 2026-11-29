#pragma once
#include "game/game.h"

namespace wwf::game {
// The hardware wait persists in the original guest stack, so states can move between original and native code.
enum class WipeCaller { select, pin_time, open_credits, close_credits, dcs_logo, generic_display, count };
void bind_screen_wipe(const Symbols &s, WipeCaller caller, const char *entry, const char *return_symbol, gsp_native_fn resume);
int begin_screen_wipe(gsp_t *c, WipeCaller caller);
bool resume_screen_wipe(gsp_t *c);
}
