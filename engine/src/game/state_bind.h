// The game's own state setup: the program image and symbols, the typed structures bound to their
// work-RAM addresses (game/state_access.cpp reads them), the restores after a snapshot, and the
// processor reset the standalone player starts from. The reference machine keeps its Machine::init
// with the same sequence; the game front-end uses these, so it names no Machine method.
#pragma once
#include <string>

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

// ROM image (rom.bin), symbols (symbols.txt), RAM/CMOS/framebuffer and the typed state, zeroed.
bool initialize_state(machine::Machine &m, const std::string &prog_dir, std::string &error);
// The typed structures at their work-RAM addresses; their layouts are checked against the symbols.
bool bind_state(machine::Machine &m, std::string &error);
// Re-read the typed structures from work RAM (after a snapshot load or a reset).
void restore_state(machine::Machine &m);
// The board's power-on processor state (the reference's gsp_reset): RAM bases and the typed
// structures are kept, the registers start empty and the reset vector is the program's entry.
void reset_processor(machine::Machine &m);

}  // namespace wwf::game
