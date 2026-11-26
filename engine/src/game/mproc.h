#pragma once
#include "game/game.h"

namespace wwf::game {
bool create_process(gsp_t *c);
bool transfer_process(gsp_t *c);
// True when dispatch returns to its caller, false when the next process takes control.
bool dispatch_next(gsp_t *c);
bool register_process_lifecycle(const SymbolLookup &sym, std::string &error);
}
