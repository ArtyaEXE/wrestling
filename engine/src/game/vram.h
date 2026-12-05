// The CPU's FILL graphics instruction, as the rewritten display interrupt uses it: the page erase
// (the shift-register mode) and the pixel fill through the game's device access. The register values
// are passed explicitly; the reference keeps gsp_fill for the translated code.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

void fill_region(machine::Machine &m, int xy, uint32_t daddr, uint32_t pitch, uint32_t dydx, uint32_t color,
                 bool shift_register, int psize);

inline void fill_region(gsp_t *c, int xy)
{
    fill_region(*machine::machine_of(c), xy, c->r[GSP_B(2)], c->r[GSP_B(3)], c->r[GSP_B(7)], c->r[GSP_B(9)],
                (c->io[0x08] & 0x0800) != 0, c->io[0x15] ? c->io[0x15] : 8);
}

}  // namespace wwf::game
