// The game's own access outside work RAM: the program ROM, CMOS, VRAM, the image ROM and the
// board's registers. The reference keeps its copies behind gsp_read/gsp_write (machine::io_read /
// io_write), so the frame-by-frame runs compare two independent implementations. The device state
// is still the machine's; the access logic is the game's.
#pragma once
#include <cstdint>

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

uint32_t read_device(machine::Machine &m, uint32_t address, int bits);
void write_device(machine::Machine &m, uint32_t address, int bits, uint32_t value);

}  // namespace wwf::game
