// The display's board state as the game sets it: the DMA window, the output reset and the queue
// entry submission. The machine keeps its methods as forwarders for the machine-side code.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

void prepare_display_window(machine::Machine &m, uint16_t top, uint16_t bottom);
void reset_display_output(machine::Machine &m, bool erase);
void submit_draw(machine::Machine &m, const DrawCommand &command);

inline void prepare_display_window(gsp_t *c, uint16_t top, uint16_t bottom)
{
    prepare_display_window(*machine::machine_of(c), top, bottom);
}
inline void reset_display_output(gsp_t *c, bool erase) { reset_display_output(*machine::machine_of(c), erase); }

}  // namespace wwf::game
