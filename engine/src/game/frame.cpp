// The standalone player's frame cycle: the display interrupt at the frame's start (DIRQ: page flip,
// input, the game's tick timer), then the game's entry table until the game waits for the next one
// (process_dispatch #lp2 / dirq_wait), a whole frame's modeled instructions, more if the game is not
// done (kStretchMax at most). The reference's Core::Impl keeps the same cycle for translated code;
// this one runs game::run_budget() over the game's own entries.
#include "game/frame.h"

#include "game/dirq.h"
#include "game/display.h"
#include "game/execution.h"
#include "game/game.h"
#include "game/mproc.h"
#include "game/ram_access.h"
#include "game/screen_wipe.h"
#include "game/vector_table.h"
#include "machine/machine.h"
#include "xlat/eq.h"

#include <cstdint>

namespace wwf::game {

namespace {
// A frame the game is not done with goes on in steps of kStretchChunk modeled instructions,
// kStretchMax at most: both fixed, not parts of a frame, so where a frame ends does not depend on
// the instructions per frame.
constexpr int32_t kStretchChunk = 16384;
constexpr int64_t kStretchMax = 4000000;
constexpr int kWrestlerProcs = 7;
constexpr uint32_t kWrestlerNumBits = 0x590;  // PLYR.EQU WRESTLERNUM in a wrestler process

// The crash fix of buddy mode (kept, the user's decision): a drone given wrestler number 7, which does not exist,
// becomes 6 (Doink).
void crash_fix(gsp_t *c, uint32_t procptrs)
{
    if (procptrs)
        for (int i = 0; i < kWrestlerProcs; i++) {
            const uint32_t p = wrestler_at_slot(c, procptrs + 32u * static_cast<uint32_t>(i));
            if (p >= machine::kRamBase && p + kWrestlerNumBits + 16 < machine::kRamEnd &&
                read_raw(c, p + kWrestlerNumBits, 16) == 7)
                write_raw(c, p + kWrestlerNumBits, 16, 6);
        }
    for (const uint32_t a : {0x010E9DD0u, 0x010EB150u})  // the buddy drones' WRESTLERNUM bytes
        if (read_raw(c, a, 8) == 7) write_raw(c, a, 8, 6);
}

void apply_powerups(gsp_t *c, const FrameCycle &cycle)
{
    if (cycle.powerup_flags && cycle.powerup_p1 && cycle.powerup_p2)
        for (const uint32_t a : {cycle.powerup_p1, cycle.powerup_p2})
            write_raw(c, a, 32, read_raw(c, a, 32) | cycle.powerup_flags);
}
}  // namespace

bool FrameCycle::idle(const machine::Machine &m) const
{
    if (m.process_frame.phase == ProcessFrame::waiting || m.process_frame.display_timer) return true;
    return state.pc == idle_lp2 || state.pc == idle_dirqw;
}

bool run_frame(machine::Machine &m, FrameCycle &cycle)
{
    gsp_t *c = &m.cpu;
    int di_line = c->io[0x0A];
    if (di_line <= 0 || di_line >= machine::kLinesPerFrame) di_line = 254;
    // The frame opens with the display interrupt, the input of the frame already there; then the game's entries
    // run until it waits for the next frame, a whole frame's instructions, more if the game is not done. So
    // everything the game does in a tick sees the same input and its course does not depend on the timing model.
    crash_fix(c, cycle.procptrs_address);
    apply_powerups(c, cycle);
    m.vcount_base = static_cast<int32_t>(static_cast<int64_t>(m.frame_insns) * di_line / machine::kLinesPerFrame);
    c->io[0x12] |= GSP_INT_DI;
    auto &frame = m.process_frame;
    const bool first_tick = frame.phase == ProcessFrame::starting;
    if (first_tick) frame.phase = ProcessFrame::external;
    const bool queue_waited = frame.phase == ProcessFrame::waiting;
    if (queue_waited) frame.phase = ProcessFrame::dispatching;
    const auto display_timer = frame.display_timer;
    frame.display_timer.reset();
    bool resumed_display_wait = false;
    bool irq_returned = false;
    int32_t budget = m.frame_insns;
    if (cycle.dirq_entry && display_interrupt_ready(c)) {
        auto irq = interrupt_state(c);
        c->budget = budget;
        bool delivered = false;
        if (frame.phase != ProcessFrame::disabled && can_deliver_display_tick(irq, c, cycle.dirq_entry)) {
            cycle.dirq_taken++;
            irq_returned = deliver_display_tick(c, cycle.dirq_entry, irq);
            delivered = true;
        } else {
            trap(c, 10, irq.pc);
            if (trap_target(c, 10) == cycle.dirq_entry) {
                cycle.dirq_taken++;
                irq_returned = handle_frame_interrupt(c, irq);
                delivered = true;
            }
        }
        // A trap that did not reach DIRQ (no DIRQ entry in this build) stays in the live continuation.
        if (delivered) apply_interrupt_state(c, irq);
        c->executed += static_cast<uint64_t>(budget - c->budget);
        budget = c->budget;
    }
    if ((first_tick || display_timer || queue_waited) && irq_returned && budget > 0 && !c->stop &&
        !c->trace && !c->block_profile && drain_pending_dma(c, interrupt_state(c).pc)) {
        c->budget = budget;
        const auto previous_slice = c->running_slice;
        c->running_slice = GSP_FRAME_SLICE;
        if (first_tick) start_frame_queue(c);
        else if (display_timer) {
            resumed_display_wait = true;
            resume_display_wait(c, *display_timer);
        } else resume_frame_queue(c);
        c->running_slice = previous_slice;
        c->executed += static_cast<uint64_t>(budget - c->budget);
        budget = c->budget;
    }
    if (display_timer && !resumed_display_wait) release_screen_wait_to_cpu(c);
    if (budget > 0) cycle.state = run_budget(c, budget);
    if (c->stop) return false;
    for (int64_t spent = 0; spent < kStretchMax && !cycle.idle(m); spent += kStretchChunk) {
        const int64_t used = static_cast<int64_t>(m.frame_insns) - c->budget + m.vcount_base;
        m.vcount_base = static_cast<int32_t>(used - (m.frame_insns - kStretchChunk));
        cycle.stretched++;
        cycle.state = run_budget(c, kStretchChunk);
        if (c->stop) return false;
    }
    m.vcount_base = 0;
    crash_fix(c, cycle.procptrs_address);
    cycle.gamstate = cycle.gamstate_address ? static_cast<int>(read_raw(c, cycle.gamstate_address, 16)) : -1;
    m.frames++;
    return true;
}

}  // namespace wwf::game
