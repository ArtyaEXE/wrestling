// The typed-state accessors, moved out of the machine: the machine's methods now forward here.
#include "game/state_access.h"

#include <algorithm>

namespace wwf::game {

ProcessSlot *process_slot(machine::Machine &m, uint32_t address)
{
    if (!m.cpu.process_ram_base) return nullptr;
    const auto offset = address - m.cpu.process_ram_base;
    const auto index = ProcessPool::index_at(offset);
    if (index < ProcessPool::count && offset == ProcessPool::offset_of(index)) return &m.processes.slots[index];
    return nullptr;
}

uint32_t *process_link(machine::Machine &m, uint32_t address)
{
    if (!m.cpu.process_ram_base) return nullptr;
    const auto head = address - machine::kRamBase;
    if (head < GSP_PROCESS_HEADS_BITS && (head & 31u) == 0) return &m.processes.heads[head / 32];
    if (auto *slot = process_slot(m, address)) return &slot->next;
    return nullptr;
}

SceneObject *scene_object(machine::Machine &m, uint32_t address)
{
    const auto offset = address - m.cpu.object_ram_base;
    constexpr auto stride = ObjectPool::slot_bytes * 8;
    if (m.cpu.object_ram_base && offset < GSP_OBJECT_POOL_BITS && offset % stride == 0)
        return &m.objects.slots[offset / stride];
    return nullptr;
}

ObjectLong *object_link(machine::Machine &m, uint32_t address)
{
    if (!m.cpu.object_ram_base) return nullptr;
    const auto head = address - (machine::kRamBase + GSP_PROCESS_HEADS_BITS);
    if (head < ObjectPool::head_bytes * 8 && (head & 31u) == 0) return &m.objects.heads[head / 32];
    if (auto *slot = scene_object(m, address)) return &slot->next;
    return nullptr;
}

uint32_t *roster_slot(machine::Machine &m, uint32_t address)
{
    const auto offset = address - m.cpu.roster_ram_base;
    return offset < GSP_ROSTER_BITS && (offset & 31) == 0 ? &m.roster[offset / 32] : nullptr;
}

FighterMotion *fighter_motion(machine::Machine &m, uint32_t address)
{
    const auto offset = address - m.cpu.process_ram_base - GSP_PROCESS_NORMAL_BITS;
    if (m.cpu.camera_ram_base && offset < GSP_PROCESS_SPECIAL_BITS && offset % GSP_PROCESS_SPECIAL_STRIDE == 0)
        return &m.fighter_motions[offset / GSP_PROCESS_SPECIAL_STRIDE];
    return nullptr;
}

void restore_fighter_animation_exit(machine::Machine &m, unsigned index)
{
    auto &state = m.fighter_animation_exits[index];
    state.reset();
    const auto address = m.fighter_motions[index].activity.continuation.read();
    if (!address) return;
    const auto first = m.legacy_fighter_animation_exits.begin(), last = m.legacy_fighter_animation_exits.end();
    const auto found = std::find(first, last, address);
    if (found != last) state = static_cast<FighterAnimationExit>(found - first);
}

}  // namespace wwf::game
