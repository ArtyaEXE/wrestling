// Registration, coverage and board services shared by the engine and the game.
#pragma once
#include "cpu/gsp.h"
#include "video/screen.h"
#include <cstdint>
#include <functional>
#include <string>

namespace wwf::native {
using SymbolLookup = std::function<uint32_t(const char *name)>;  // 0 if unknown

inline uint32_t need(const SymbolLookup &sym, const char *name, std::string &error)
{
    const uint32_t a = sym(name);
    if (!a && error.empty()) error = std::string("symbol not found: ") + name;
    return a;
}

// Registers every replacement. Returns false (with a message) if a label or data symbol is missing.
bool register_all(const SymbolLookup &sym, std::string &error, bool free_play_entry = false);

// One line per replacement: label, native runs, declined (original ran).
std::string report(uint64_t executed = 0);  // executed: all instructions run (gsp_t::executed)

// ---- coverage probes ---------------------------------------------------------------------------------------------
// A Probe at namespace scope names a branch of native code ("adjust_health/combo"); hit(p) counts it. All probes
// exist from program start, so report() lists the ones no session reached too: those branches have not been
// compared with the original yet.
struct Probe {
    const char *name;
    uint64_t hits = 0;
    Probe *next;
    explicit Probe(const char *n);
};
inline void hit(Probe &p) { p.hits++; }

// The engine's screen (set by core_machine.cpp; null without one): the display interrupt shows and erases its pages,
// the palette transfer fills its color RAM.
void set_screen(video::Screen *s);
video::Screen *screen();
// The board's input words (active low) as the engine gives them (set by core_machine.cpp; null: the board's registers):
// the player switches, the coins / starts / test, the player switches 2, the dip switches. The game reads each through a
// pointer variable (_switch_addr...: the address depends on the board's I/O map); natives keep reading the pointer.
// Also the beam's position the engine's frame is at (HCOUNT, VCOUNT): the game stirs its random numbers with it.
enum InputWord { kInSwitch = 0, kInCoins = 1, kInSwitch2 = 2, kInDip = 3, kInHcount = 4, kInVcount = 5 };
using InputWordFn = uint16_t (*)(void *user, int which, uint32_t board_addr);
void set_input_words(InputWordFn fn, void *user);
// MOVE *Rs,Rd (field 0) of the input word `which` at board_addr: the engine's word, extended as the field is, N/Z set.
uint32_t in_word(gsp_t *c, int which, uint32_t board_addr);
} // namespace wwf::native
