#include "game/move_dispatch.h"

namespace wwf::game {
bool unsupported_move_transfer(gsp_t *c, uint32_t target, MoveTransfer transfer)
{
    return transfer == MoveTransfer::call ? call(c, target) : jump(c, target);
}

bool invalid_fighter_control(gsp_t *c, uint32_t source_table, uint32_t index, MoveTransfer transfer)
{
    const auto offset = transfer == MoveTransfer::call ? gsp_sll(c, index, 5) : 32 * index;
    const auto slot = gsp_add(c, offset, source_table, 0);
    set_result_flags(c, c->r[A0] = rd_long(c, slot));
    return unsupported_move_transfer(c, c->r[A0], transfer);
}
}
