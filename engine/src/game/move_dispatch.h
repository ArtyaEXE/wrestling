#pragma once
#include "game/game.h"

namespace wwf::game {
struct BlockActions {
    uint32_t mode, idle, push, push_inputs;
};

const BlockActions *find_block_actions(uint32_t mode);

enum class MoveTransfer { call, tail };
bool unsupported_move_transfer(gsp_t *c, uint32_t target, MoveTransfer transfer);
}
