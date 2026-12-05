#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The game's work RAM (512 KB at GSP_RAM_BASE). The engine's object: the machine hands the array to it at boot
// (Machine::init), the fast read/write path (machine/cpu/gsp.h) and the game code share these bytes. It is not a
// machine symbol: the game's own EXE defines it, so it does not pull the CPU core in.
extern uint8_t *game_ram_bytes;

#ifdef __cplusplus
}
#endif
