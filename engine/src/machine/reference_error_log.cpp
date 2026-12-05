#include "game/game.h"

namespace wwf::game {
bool invoke_error_log(gsp_t *c, uint32_t errorlog, uint32_t caller, uint32_t code, int depth)
{
    return call(c, errorlog, {{A1, caller}, {A2, code}}, depth);
}

bool report_error_from(gsp_t *c, uint32_t errorlog, unsigned code, uint32_t caller)
{
    gsp_push(c, c->r[A1]);
    gsp_push(c, c->r[A2]);
    GSP_NZ(c, code);
    c->v = 0;
    if (!invoke_error_log(c, errorlog, caller, code, 1)) return false;
    c->r[A2] = gsp_pop(c);
    c->r[A1] = gsp_pop(c);
    return true;
}
} // namespace wwf::game
