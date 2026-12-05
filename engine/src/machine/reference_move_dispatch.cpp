#include "game/move_dispatch.h"

namespace wwf::game {
bool unsupported_move_transfer(gsp_t *c, uint32_t target, MoveTransfer transfer)
{
    return transfer == MoveTransfer::call ? call(c, target) : jump(c, target);
}
}
