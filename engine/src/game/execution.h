// The game's own execution helpers: the invalid-state fault, and the synchronous call/run over the
// game's native entry table (game/execution.cpp). With translated modules linked the reference path
// inside those functions still uses the machine's dispatcher.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

inline void fault(machine::Machine &m, uint32_t pc, const char *what)
{
    m.cpu.fault = what;
    m.cpu.fault_pc = pc;
    m.cpu.stop = 1;
}

inline void fault(gsp_t *c, uint32_t pc, const char *what) { fault(*machine::machine_of(c), pc, what); }

// The build's mode: with translated modules linked (the reference build) the game must keep the
// board's legacy paths; the standalone player has none. The game asks this, not gsp_nmodules.
bool translated_modules();

bool call_routine(gsp_t *c, uint32_t addr);
bool run_until(gsp_t *c, uint32_t addr, uint32_t stop);
bool service_interrupt(gsp_t *c, uint32_t return_pc);
void trap(gsp_t *c, int n, uint32_t return_pc);
// One frame slice over the game's direct entries (the machine's gsp_run with no translated code):
// services pending traps, follows the entry table, charges the modeled instructions, stops at the
// budget or the first fault. The reference build uses the machine's dispatcher.
void run_budget(gsp_t *c, int32_t budget);

}  // namespace wwf::game
