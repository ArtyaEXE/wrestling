#include "game/lockup.h"
#include "machine/machine.h"
#include "game/native_entries.h"
#include "game/vector_table.h"
#include "game/execution.h"

namespace wwf::game {

LockupHandlers bind_lockup(const Symbols &s)
{
    return {s("badtrap29"), s("badtrap"), s("ERRORLOG")};
}

bool try_complete_lockup(gsp_t *c, const LockupHandlers &handlers, uint32_t resume)
{
    // TRAP saves PC and status, badtrap saves A1/A2, and ERRORLOG pushes a return and six registers.
    constexpr uint32_t stack_bits = (2 + 2 + 1 + 6) * 32;
    const auto sp = stack_pointer(c);
    if (c->stop || (sp & 31) || sp < machine::kRamBase + stack_bits || sp > machine::kRamEnd ||
        gsp_irq_ready(c) || (translated_modules() && c->block_profile) ||
        trap_target(c, 29) != handlers.vector_target || find_native(handlers.vector_target) ||
        find_native(handlers.handler) || find_native(handlers.error_log))
        return false;

    // The release ERRORLOG only saves and restores registers. RETI restores the incoming status.
    ++c->traps;
    set_program_counter(c, resume);
    return true;
}

bool run_legacy_lockup(gsp_t *c, uint32_t resume)
{
    trap(c, 29, resume);
    return run_until(c, program_counter(c), resume);
}

}
