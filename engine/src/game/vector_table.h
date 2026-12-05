// The game's trap vector table: what the rewritten code asks for when it validates that a board
// entry still points where it expects (the display interrupt, the DMA, the security trap, the lockup
// vector). The reference keeps its copy behind gsp_trap_target; with translated modules linked the
// target is the original's vector word in ROM, in the standalone game it is the bound symbol.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

uint32_t trap_target(machine::Machine &m, int number);

inline uint32_t trap_target(gsp_t *c, int number) { return trap_target(*machine::machine_of(c), number); }

}  // namespace wwf::game
