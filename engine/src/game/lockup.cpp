#include "game/lockup.h"
#include "machine/machine.h"

namespace wwf::game {

LockupHandlers bind_lockup(const Symbols &s)
{
    return {s("badtrap29"), s("badtrap"), s("ERRORLOG")};
}

bool try_complete_lockup(gsp_t *c, const LockupHandlers &handlers, uint32_t resume)
{
    constexpr uint32_t vector = 0xffffffe0u - 29 * 32;
    // TRAP saves PC and status, badtrap saves A1/A2, and ERRORLOG pushes a return and six registers.
    constexpr uint32_t stack_bits = (2 + 2 + 1 + 6) * 32;
    const auto sp = c->r[SP];
    if (c->stop || (sp & 31) || sp < machine::kRamBase + stack_bits || sp > machine::kRamEnd ||
        gsp_irq_ready(c) || (gsp_nmodules && c->block_profile) ||
        gsp_rd(c, vector, 32) != handlers.vector_target || gsp_native_find(handlers.vector_target) ||
        gsp_native_find(handlers.handler) || gsp_native_find(handlers.error_log))
        return false;

    // The release ERRORLOG only saves and restores registers. RETI restores the incoming status.
    ++c->traps;
    c->pc = resume;
    return true;
}

bool run_legacy_lockup(gsp_t *c, uint32_t resume)
{
    gsp_trap(c, 29, resume);
    return gsp_run_until(c, c->pc, resume) != 0;
}

}
