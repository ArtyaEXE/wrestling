// The game's execution layer: synchronous calls and runs of the game's native entry table. The
// autonomous player has no translated code, so the machine's dispatcher (cpu.cpp) has nothing to
// do there; this module runs the game's own entries with the same rules (the same stack pushes, the
// same trap/interrupt servicing, the same 20M dispatch limit). With translated modules linked
// (gsp_nmodules != 0) the reference keeps the machine's implementation, so the game can still call
// into the original code; that branch is the remaining reference dependency until the build split.
#include "game/execution.h"

#include "game/game.h"
#include "game/native_entries.h"
#include "game/processor_state.h"
#include "game/ram_access.h"
#include "game/vector_table.h"

namespace wwf::game {

namespace {

// The highest-priority interrupt that is pending, enabled and allowed (IE) as a trap number, or -1.
int pending_trap(const gsp_t *c)
{
    const uint16_t p = static_cast<uint16_t>(c->io[0x11] & c->io[0x12]);
    if (!(c->st_rest & GSP_ST_IE) || !p) return -1;
    if (p & GSP_INT_HI) return 9;
    if (p & GSP_INT_DI) return 10;
    if (p & GSP_INT_WV) return 11;
    if (p & GSP_INT_X1) return 1;
    if (p & GSP_INT_X2) return 2;
    return -1;
}

// One synchronous run over the game's direct entries: the machine's run_until without translated
// code or a module table.
bool standalone_run(gsp_t *c, uint32_t addr, uint32_t stop, bool service_pending)
{
    constexpr int32_t kLimit = 20000000;  // code that does not get there (a sleep, a loop): the machine stops
    const auto outer_slice = c->running_slice;
    c->running_slice = GSP_SYNC_CALL;  // The caller may need to stop exactly at a saved process continuation.
    const int32_t saved = c->budget;
    set_program_counter(c, addr);
    c->budget = kLimit;
    while (!c->stop && (program_counter(c) != stop || (service_pending && gsp_irq_ready(c)))) {
        if (c->budget <= 0) {
            fault(c, addr, "code run from native code did not come back");
            break;
        }
        if (const int t = pending_trap(c); t >= 0) trap(c, t, program_counter(c));
        const int32_t before = c->budget;
        ++c->sync_dispatches;
        if (!has_natives() || !is_direct_native(program_counter(c))) {
            fault(c, program_counter(c), "jump to an address outside the game's code");
            break;
        }
        if (gsp_irq_ready(c)) continue;
        gsp_native *entry = find_native(program_counter(c));
        if (!entry || c->budget < entry->max_insns || !entry->fn(c)) {
            fault(c, program_counter(c), "direct C++ entry declined");
            break;
        }
        ++entry->calls;
        c->executed += static_cast<uint64_t>(before - c->budget);
    }
    c->budget = saved;
    c->running_slice = outer_slice;
    return !c->stop;
}

}  // namespace

// The game's continuation and stack. In the standalone player they are the execution layer's own record and
// the CPU registers mirror them for code not rewritten yet; the reference build runs translated modules that
// move the CPU registers themselves, so there the accessors are the registers.
#ifdef WWF_REFERENCE
uint32_t stack_pointer(const gsp_t *c) { return c->r[GSP_SP]; }
void set_stack_pointer(gsp_t *c, uint32_t sp) { c->r[GSP_SP] = sp; }
uint32_t program_counter(const gsp_t *c) { return c->pc; }
void set_program_counter(gsp_t *c, uint32_t pc) { c->pc = pc; }
void seed_execution_state(gsp_t *c, uint32_t pc, uint32_t sp)
{
    c->pc = pc;
    c->r[GSP_SP] = sp;
}
#else
uint32_t stack_pointer(const gsp_t *c)
{
    return machine::machine_of(const_cast<gsp_t *>(c))->execution.sp;
}

void set_stack_pointer(gsp_t *c, uint32_t sp)
{
    machine::machine_of(c)->execution.sp = sp;
}

uint32_t program_counter(const gsp_t *c)
{
    return machine::machine_of(const_cast<gsp_t *>(c))->execution.pc;
}

void set_program_counter(gsp_t *c, uint32_t pc)
{
    machine::machine_of(c)->execution.pc = pc;
}

void seed_execution_state(gsp_t *c, uint32_t pc, uint32_t sp)
{
    auto &m = *machine::machine_of(c);
    m.execution.pc = pc;
    m.execution.sp = sp;
}
#endif

// The running continuation: the game's own dispatcher leaves the pc and the stack pointer in the execution
// state; this layer captures and applies them, so the frame cycle and its interrupt handler carry the record.
InterruptState interrupt_state(gsp_t *c)
{
    InterruptState state;
    state.pc = program_counter(c);
    state.sp = stack_pointer(c);
    state.status = status(c);
    return state;
}

void apply_interrupt_state(gsp_t *c, const InterruptState &state)
{
    set_program_counter(c, state.pc);
    set_stack_pointer(c, state.sp);
    set_status(c, state.status);
}

bool translated_modules()
{
#ifdef WWF_REFERENCE
    return gsp_nmodules != 0;
#else
    return false;
#endif
}

bool run_until(gsp_t *c, uint32_t addr, uint32_t stop)
{
#ifdef WWF_REFERENCE
    if (gsp_nmodules) return gsp_run_until(c, addr, stop) != 0;
#endif
    return standalone_run(c, addr, stop, false);
}

bool service_interrupt(gsp_t *c, uint32_t return_pc)
{
#ifdef WWF_REFERENCE
    if (gsp_nmodules) return gsp_service_interrupt(c, return_pc) != 0;
#endif
    if (!gsp_irq_ready(c)) return true;
    // Completing a DMA command can immediately raise X1 again, before the interrupted instruction runs.
    return standalone_run(c, return_pc, return_pc, true);
}

bool call_routine(gsp_t *c, uint32_t addr)
{
#ifdef WWF_REFERENCE
    if (gsp_nmodules) return gsp_call(c, addr) != 0;
#endif
    ++c->sync_calls;
    if (c->call_profile) c->call_profile->record(c->call_profile->user, addr);
    push_word(c, kGspBack);  // a return address no code has: the routine's RETS lands there
    return standalone_run(c, addr, kGspBack, false);
}

void trap(gsp_t *c, int n, uint32_t return_pc)
{
#ifdef WWF_REFERENCE
    if (gsp_nmodules) {
        gsp_trap(c, n, return_pc);
        return;
    }
#endif
    ++c->traps;
    push_word(c, return_pc);
    push_word(c, status(c));
    c->st_rest &= ~(GSP_ST_IE | GSP_ST_PBX);
    set_program_counter(c, trap_target(c, n));
}

// One frame slice over the game's direct entries: the machine's gsp_run with no translated code or
// module table. The reference build keeps the machine's dispatcher.
InterruptState run_budget(gsp_t *c, int32_t budget)
{
#ifdef WWF_REFERENCE
    gsp_run(c, budget);
    return interrupt_state(c);
#else
    const auto outer_slice = c->running_slice;
    c->running_slice = GSP_FRAME_SLICE;
    c->budget = budget;
    while (c->budget > 0 && !c->stop) {
        if (const int t = pending_trap(c); t >= 0) trap(c, t, program_counter(c));
        c->hist[c->hist_pos++ & 63] = program_counter(c);
        if (c->trace) c->trace(c, c->trace_user);
        const int32_t before = c->budget;
        ++c->frame_dispatches;
        if (gsp_irq_ready(c)) continue;
        if (!has_natives() || !is_direct_native(program_counter(c))) {
            fault(c, program_counter(c), "jump to an address outside the game's code");
            break;
        }
        gsp_native *entry = find_native(program_counter(c));
        if (!entry || c->budget < entry->max_insns || !entry->fn(c)) {
            fault(c, program_counter(c), "direct C++ entry declined");
            break;
        }
        ++entry->calls;
        c->executed += static_cast<uint64_t>(before - c->budget);
    }
    c->running_slice = outer_slice;
    return interrupt_state(c);
#endif
}

}  // namespace wwf::game
