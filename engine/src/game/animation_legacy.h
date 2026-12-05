#pragma once

#include "game/game.h"

namespace wwf::game {

void bind_animation_legacy(const Symbols &symbols);
uint32_t animation_command_address(gsp_t *cpu, unsigned opcode);
bool defer_unknown_animation_opcode(gsp_t *cpu, unsigned opcode, uint32_t pc);
bool call_legacy_animation_opcode(gsp_t *cpu, int depth);
int jump_legacy_animation_opcode(gsp_t *cpu);
bool call_unknown_animation_callback(gsp_t *cpu, uint32_t target);

void bind_particle_animation_legacy(const Symbols &symbols);
uint32_t particle_command_address(gsp_t *cpu, unsigned opcode);
bool call_unknown_particle_callback(gsp_t *cpu, uint32_t target, uint32_t particle, uint32_t sprite,
                                    unsigned caller_slots);

void bind_crowd_animation_legacy(const Symbols &symbols);
uint32_t crowd_command_address(gsp_t *cpu, unsigned opcode);
bool defer_crowd_opcode(gsp_t *cpu, uint32_t pc, unsigned caller_slots);
bool run_crowd_callback(gsp_t *cpu, uint32_t target, unsigned caller_slots);
int resume_unknown_crowd_parent(gsp_t *cpu, uint32_t target);
bool write_board_crowd_return(gsp_t *cpu, uint32_t stack, uint32_t address, std::optional<uint32_t> argument);
bool defer_background_actor(gsp_t *cpu, uint32_t target);

} // namespace wwf::game
