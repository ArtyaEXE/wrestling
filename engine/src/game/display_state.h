// The display's board state as the game sets it: the DMA window, the output reset and the queue
// entry submission. The machine keeps its methods as forwarders for the machine-side code.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

void prepare_display_window(machine::Machine &m, uint16_t top, uint16_t bottom);
void reset_display_output(machine::Machine &m, bool erase);
void submit_draw(machine::Machine &m, const DrawCommand &command);
void show_display_page(machine::Machine &m, uint16_t start, bool latch_scanline);
void stop_display_commands(machine::Machine &m);

inline void prepare_display_window(gsp_t *c, uint16_t top, uint16_t bottom)
{
    prepare_display_window(*machine::machine_of(c), top, bottom);
}
inline void reset_display_output(gsp_t *c, bool erase) { reset_display_output(*machine::machine_of(c), erase); }
inline void show_display_page(gsp_t *c, uint16_t start, bool latch_scanline)
{
    show_display_page(*machine::machine_of(c), start, latch_scanline);
}
inline void stop_display_commands(gsp_t *c) { stop_display_commands(*machine::machine_of(c)); }

}  // namespace wwf::game
