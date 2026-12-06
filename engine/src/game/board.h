// The board's registers and sound port as game code uses them (game/board.cpp). The reference's
// Machine::read16 / write16 keep their own copies for the CPU's gsp_read / gsp_write.
#pragma once
#include <cstdint>

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

uint32_t read_register(machine::Machine &m, uint32_t a);
void write_register(machine::Machine &m, uint32_t a, uint16_t v);
bool set_io_map(machine::Machine &m, unsigned mode);

bool try_reset_sound(machine::Machine &m, uint32_t control);
bool try_send_boot_pulse(machine::Machine &m, uint32_t output, uint8_t byte);
bool try_send_sound_command(machine::Machine &m, uint32_t output, uint32_t status, uint16_t command);

}  // namespace wwf::game
