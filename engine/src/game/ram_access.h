// The game's own access to the machine's memory (milestone 5). The rewritten code reads and writes
// through these functions instead of the CPU's gsp_read/gsp_write: the game's memory dependency is
// then the game's, and a C wrapper that only the reference has cannot stand in for it.
//
// The contract names no CPU state: it takes the machine whose RAM and typed regions the game works
// on (the RAM object itself moves into the game in the next step). A work-RAM access is answered
// here through its six paths - the list heads, the projected regions, the object pool and its two
// edges, the process windows, the gameplay audio and the plain bytes; an address outside work RAM
// (the program ROM, CMOS, VRAM, the image ROM, the board's registers) goes to the game's device
// access, game/io_access.h. A work-RAM access never reaches it.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "game/execution_state.h"
#include "machine/machine.h"

namespace wwf::game {

uint32_t read_memory(machine::Machine &m, uint32_t address, int bits);
void write_memory(machine::Machine &m, uint32_t address, int bits, uint32_t value);

// The forms the game code used to take from the CPU header. `field` is the CPU's field register
// (0: words as the game reads them, with the field's sign extension; 1: stack entries).
inline uint32_t read_raw(gsp_t *c, uint32_t a, int bits) { return read_memory(*machine::machine_of(c), a, bits); }
inline void write_raw(gsp_t *c, uint32_t a, int bits, uint32_t v) { write_memory(*machine::machine_of(c), a, bits, v); }
inline uint32_t load_field(gsp_t *c, uint32_t a, int f)
{
    const uint32_t v = read_raw(c, a, c->fs[f]);
    return c->fe[f] ? gsp_sext(v, c->fs[f]) : v;
}
inline void store_field(gsp_t *c, uint32_t a, int f, uint32_t v) { write_raw(c, a, c->fs[f], gsp_zext(v, c->fs[f])); }

// The process stacks are plain work RAM; these are the two stack operations of the game's own execution
// state (game/execution_state.h), the same words and depth the original uses.
inline void push_word(gsp_t *c, uint32_t v)
{
    const auto sp = stack_pointer(c) - 32;
    set_stack_pointer(c, sp);
    write_raw(c, sp, 32, v);
}
inline uint32_t pop_word(gsp_t *c)
{
    const auto sp = stack_pointer(c);
    const auto v = read_raw(c, sp, 32);
    set_stack_pointer(c, sp + 32);
    return v;
}

// Memory (bit addresses). Words are read as the game reads them (field 0: its sign extension).
inline uint32_t rd_word(gsp_t *c, uint32_t a) { return load_field(c, a, 0); }
inline uint32_t rd_long(gsp_t *c, uint32_t a) { return read_raw(c, a, 32); }
inline void wr_word(gsp_t *c, uint32_t a, uint32_t v) { write_raw(c, a, 16, v & 0xFFFFu); }
inline void wr_long(gsp_t *c, uint32_t a, uint32_t v)
{
    if (a == 0x010E7450u && std::getenv("WWF_ZVEL_TRACE"))
        std::fprintf(stderr, "zvel write %08X pc %08X\n", v, program_counter(c));
    write_raw(c, a, 32, v);
}

}  // namespace wwf::game
