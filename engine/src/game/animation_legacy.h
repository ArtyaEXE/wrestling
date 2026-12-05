#pragma once

#include "game/game.h"

namespace wwf::game {

void bind_animation_legacy(const Symbols &symbols);
uint32_t animation_command_address(gsp_t *cpu, unsigned opcode);
bool defer_unknown_animation_opcode(gsp_t *cpu, unsigned opcode, uint32_t pc);
bool call_legacy_animation_opcode(gsp_t *cpu, int depth);
int jump_legacy_animation_opcode(gsp_t *cpu);
bool call_unknown_animation_callback(gsp_t *cpu, uint32_t target);

} // namespace wwf::game
