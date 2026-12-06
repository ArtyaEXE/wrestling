// The game's own continuation and stack pointer. The execution layer (game/execution.cpp) owns them: the
// standalone player runs the game's entries over this record, and the CPU's pc/SP registers are only the
// compatibility view that the reference build uses and that the game code not rewritten yet still reads.
// The reference build (WWF_REFERENCE) maps these accessors straight onto the CPU registers.
#pragma once
#include <cstdint>

#include "cpu/gsp.h"

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

struct ExecutionState {
    uint32_t pc = 0;
    uint32_t sp = 0;
};

uint32_t stack_pointer(const gsp_t *c);
void set_stack_pointer(gsp_t *c, uint32_t sp);
uint32_t program_counter(const gsp_t *c);
void set_program_counter(gsp_t *c, uint32_t pc);

// Seeds the game state from the CPU after a machine reset or a state load.
void sync_execution_state(machine::Machine &m);

}  // namespace wwf::game
