// The standalone player's frame cycle (game/frame.cpp): the board's display interrupt at the frame's
// start, the game's process-queue dispatch, and the instructions the game's tick is modeled to use.
// The reference's Core::Impl keeps the same cycle for the translated code; this one runs the game's
// own C++ entries only (game/execution.cpp run()).
#pragma once
#include <cstdint>

#include "game/interrupt.h"

namespace wwf::machine {
struct Machine;
}

namespace wwf::game {

struct FrameCycle {
    uint32_t dirq_entry = 0;      // symbol DIRQ; 0: no display interrupt bound
    uint32_t idle_lp2 = 0;        // the game's wait for the next frame (process_dispatch #lp2)
    uint32_t idle_dirqw = 0;      // ... and dirq_wait's loop
    uint32_t gamstate_address = 0;
    uint32_t powerup_p1 = 0, powerup_p2 = 0;
    unsigned powerup_flags = 0;
    uint32_t procptrs_address = 0;  // the buddy-mode crash fix's roster slots
    int gamstate = -1;
    InterruptState state;         // the continuation the last run stopped at (the frame's interrupt context)
    uint64_t dirq_taken = 0;
    uint64_t stretched = 0;

    bool idle(const machine::Machine &m) const;
};

bool run_frame(machine::Machine &m, FrameCycle &cycle);

}  // namespace wwf::game
