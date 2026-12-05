#pragma once
#include <array>
#include "game/game.h"

namespace wwf::game {
struct BlockActions {
    uint32_t mode, idle, push, push_inputs;
};

const BlockActions *find_block_actions(uint32_t mode);

enum class FighterModeAction : uint32_t {
    generated, idle, attached, waiting_for_animation, master, block, bouncing, puppet, in_air, dead
};

struct FighterModeRoute {
    uint32_t address;
    FighterModeAction action;
};

struct FighterModeRoutes {
    uint32_t character, entry, source_table;
    std::array<FighterModeRoute, 26> modes;
};

const FighterModeRoutes *find_fighter_modes(uint32_t entry);
bool execute_fighter_move(gsp_t *c, uint32_t character);

enum class MoveTransfer { call, tail };
bool unsupported_move_transfer(gsp_t *c, uint32_t target, MoveTransfer transfer);
bool invalid_fighter_control(gsp_t *c, uint32_t source_table, uint32_t index, MoveTransfer transfer);
}
