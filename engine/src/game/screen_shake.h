#pragma once
#include "game/mproc.h"

namespace wwf::game {
void bind_screen_shake(const Symbols &s);
bool start_screen_shake(gsp_t *c);
bool try_start_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &inherited);
bool spawn_screen_shake(gsp_t *c, uint32_t parent, uint32_t duration, const ProcessLocals &locals);
std::optional<ProcessLocals> tick_screen_shake(gsp_t *c, bool starting, ProcessLocals locals);
bool register_screen_shake(const SymbolLookup &sym, std::string &error);

namespace shake_state {
inline constexpr uint32_t last_sample = 9;
struct Addresses { uint32_t active, offset, world_y, sine, decay, child, wake, sleep, die; };
extern Addresses shake;
extern native::Probe ignored, replaced, applied, wrapped, finished, direct_request, direct_tick;
}
}
