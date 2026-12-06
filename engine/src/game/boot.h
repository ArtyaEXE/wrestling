// The free-play edition's cold start and its Start/Continue entry: the game data setup both players
// use (the reference's Core::Impl and the standalone game front-end). The board's reset vector,
// diagnostic screens and service switches belong to the arcade boot, which only the reference has.
#pragma once
#include <string>

#include "cpu/gsp.h"

namespace wwf {
class Core;
namespace machine {
struct Machine;
}
}

namespace wwf::game {

// `natives`: the C++ entry table is in use (the free-play startup calls the game's functions
// directly); `dip_on`: the configured DIP switches in the game's bit order (dip_init's startup words).
bool start_free_play(Core &core, machine::Machine &m, bool natives, unsigned dip_on, std::string &error);

// The free-play Start/Continue entry: a Start or Continue in the free-play edition refreshes the HUD
// without touching the coin ledger or the cabinet's high-score expiry counter.
int free_player_entry(gsp_t *c);

}  // namespace wwf::game
