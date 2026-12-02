#pragma once
#include "game/game.h"

namespace wwf::game {
// The hardware wait persists in the original guest stack, so states can move between original and native code.
enum class WipeCaller { select, pin_time, open_credits, close_credits, dcs_logo, generic_display, story, champion_intro, champion_solo, champion_team, count };
void bind_screen_wipe(const Symbols &s, WipeCaller caller, const char *entry, const char *return_symbol, gsp_native_fn resume);
void bind_match_wipe(const Symbols &s);
int begin_match_wipe(gsp_t *c,bool pregame = false);
int begin_screen_wipe(gsp_t *c, WipeCaller caller);
// Called with the timer value captured by dirq_wait in A0.
bool park_display_wait(gsp_t *c);
void resume_display_wait(gsp_t *c, uint32_t previous_timer);
bool resume_screen_wipe(gsp_t *c);
bool register_screen_wipe(const SymbolLookup &sym, std::string &error);
}
