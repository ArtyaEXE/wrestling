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

bool invalid_fighter_control(gsp_t *c, uint32_t source_table, uint32_t index, MoveTransfer transfer)
{
    return unsupported_move_transfer(c, source_table + 32 * index, transfer);
}
}
