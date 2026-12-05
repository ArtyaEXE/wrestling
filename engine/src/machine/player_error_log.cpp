#include "game/game.h"
#include "xlat/error_log.inc"

namespace wwf::game {
namespace {
bool complete_error_log(gsp_t *c, uint32_t address)
{
    if (c->stop) return false;
    // In the release program ERRORLOG preserves the registers and returns.
    if (address == diagnostic_abi::error_log) return true;
    c->fault = "unknown release diagnostics target";
    c->fault_pc = address;
    c->stop = 1;
    return false;
}
}

bool invoke_error_log(gsp_t *c, uint32_t errorlog, uint32_t caller, uint32_t code, int)
{
    c->r[A1] = caller;
    c->r[A2] = code;
    return complete_error_log(c, errorlog);
}

bool report_error_from(gsp_t *c, uint32_t errorlog, unsigned code, uint32_t)
{
    GSP_NZ(c, code);
    c->v = 0;
    return complete_error_log(c, errorlog);
}
} // namespace wwf::game
