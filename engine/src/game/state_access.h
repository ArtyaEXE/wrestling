// The game's access to the machine's typed state: the process pool, the scene objects, the roster
// and the fighter motion table. The machine keeps its methods as thin forwarders for the benches and
// the machine-side adapters; the game code calls these, so it names no Machine method.
#pragma once
#include <cstdint>

#include "machine/machine.h"

namespace wwf::game {

ProcessSlot *process_slot(machine::Machine &m, uint32_t address);
uint32_t *process_link(machine::Machine &m, uint32_t address);
SceneObject *scene_object(machine::Machine &m, uint32_t address);
ObjectLong *object_link(machine::Machine &m, uint32_t address);
uint32_t *roster_slot(machine::Machine &m, uint32_t address);
FighterMotion *fighter_motion(machine::Machine &m, uint32_t address);
void restore_fighter_animation_exit(machine::Machine &m, unsigned index);

// The board symbols the machine bound from symbols.txt (the game's own lookup).
inline uint32_t symbol(const machine::Machine &m, const std::string &name)
{
    const auto it = m.symbols.find(name);
    return it == m.symbols.end() ? 0 : it->second;
}

inline ProcessSlot *process_slot(gsp_t *c, uint32_t address) { return process_slot(*machine::machine_of(c), address); }
inline uint32_t *process_link(gsp_t *c, uint32_t address) { return process_link(*machine::machine_of(c), address); }
inline ObjectLong *object_link(gsp_t *c, uint32_t address) { return object_link(*machine::machine_of(c), address); }
inline uint32_t *roster_slot(gsp_t *c, uint32_t address) { return roster_slot(*machine::machine_of(c), address); }
inline FighterMotion *fighter_motion(gsp_t *c, uint32_t address) { return fighter_motion(*machine::machine_of(c), address); }
inline void restore_fighter_animation_exit(gsp_t *c, unsigned index)
{
    restore_fighter_animation_exit(*machine::machine_of(c), index);
}

}  // namespace wwf::game
