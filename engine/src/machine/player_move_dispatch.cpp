#include "game/move_dispatch.h"

namespace wwf::game {
bool unsupported_move_transfer(gsp_t *c, uint32_t target, MoveTransfer)
{
    if (!c->stop) {
        c->fault = "unsupported combat transition";
        c->fault_pc = target;
        c->stop = 1;
    }
    return false;
}
}
