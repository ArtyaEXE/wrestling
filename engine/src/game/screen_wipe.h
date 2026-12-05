#pragma once
#include "game/game.h"
#include "game/process_frame.h"

namespace wwf::game {
// Saved states retain the original return words for compatibility.
void bind_screen_wipe(const Symbols &s, WipeCaller caller, const char *entry, const char *return_symbol, gsp_native_fn resume);
void bind_match_wipe(const Symbols &s);
int begin_match_wipe(gsp_t *c,bool pregame = false);
int begin_special_wipe(gsp_t *c, WipeCaller caller);
int begin_screen_wipe(gsp_t *c, WipeCaller caller);
// Called with the timer value captured by dirq_wait in A0.
bool park_display_wait(gsp_t *c, uint32_t previous_timer);
void resume_display_wait(gsp_t *c, uint32_t previous_timer);
void release_screen_wait_to_cpu(gsp_t *c);
void restore_screen_transition(gsp_t *c);
bool resume_screen_wipe(gsp_t *c);
bool register_screen_wipe(const SymbolLookup &sym, std::string &error);
}
