#pragma once
#include "game/game.h"

namespace wwf::game {
struct LockupHandlers {
    uint32_t vector_target, handler, error_log;
};

LockupHandlers bind_lockup(const Symbols &s);
bool try_complete_lockup(gsp_t *c, const LockupHandlers &handlers, uint32_t resume);
bool run_legacy_lockup(gsp_t *c, uint32_t resume);
}
