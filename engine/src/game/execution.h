// The game's own execution helpers. The invalid-state fault used to come from the CPU's
// gsp_unimplemented; it now lives here, with the same three fields. The machine keeps its copy for
// the reference and the translated code.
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

}  // namespace wwf::game
