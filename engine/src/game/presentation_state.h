// The presentation continuations' legacy words: which board words a pending presentation task
// leaves in the process slot's taunt field, and the projection itself. The machine keeps its
// methods as forwarders (save_state uses the words too).
#pragma once
#include <cstdint>
#include <utility>

#include "machine/machine.h"

namespace wwf::game {

std::pair<PresentationWords, unsigned> legacy_presentation_words(const machine::Machine &m,
                                                                 const PresentationContinuation &task);
void project_presentation_taunt_word(machine::Machine &m, uint32_t owner, uint32_t stack,
                                     const PresentationContinuation &task);

inline void project_presentation_taunt_word(gsp_t *c, uint32_t owner, uint32_t stack,
                                            const PresentationContinuation &task)
{
    project_presentation_taunt_word(*machine::machine_of(c), owner, stack, task);
}

}  // namespace wwf::game
