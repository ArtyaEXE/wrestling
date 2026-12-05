#include "game/animation_legacy.h"
#include "game/crowd_tracks.h"
#include "xlat/crowd_animation.inc"
#include "xlat/fighter_animation.inc"
#include "xlat/particle_animation.inc"
#include <algorithm>
#include <array>

namespace wwf::game {
namespace {
bool unsupported_opcode(gsp_t *c, uint32_t pc)
{
    c->fault = "unsupported fighter animation opcode";
    c->fault_pc = pc;
    c->stop = 1;
    return false;
}
} // namespace

void bind_animation_legacy(const Symbols &) {}

uint32_t animation_command_address(gsp_t *c, unsigned opcode)
{
    // The original table address plus any shipped ordinal never carries.
    c->c = 0;
    return animation_abi::fighter_commands[opcode].address;
}

bool defer_unknown_animation_opcode(gsp_t *c, unsigned, uint32_t pc)
{
    return unsupported_opcode(c, pc);
}

bool call_legacy_animation_opcode(gsp_t *c, int)
{
    return unsupported_opcode(c, c->r[A4]);
}

int jump_legacy_animation_opcode(gsp_t *c)
{
    unsupported_opcode(c, c->r[A4]);
    return 1;
}

bool call_unknown_animation_callback(gsp_t *c, uint32_t target)
{
    c->fault = "unknown ANI_CODE callback";
    c->fault_pc = target;
    c->stop = 1;
    return false;
}

void bind_particle_animation_legacy(const Symbols &) {}

uint32_t particle_command_address(gsp_t *c, unsigned opcode)
{
    c->c = 0;
    return animation_abi::particle_commands[opcode].address;
}

bool call_unknown_particle_callback(gsp_t *c, uint32_t target, uint32_t, uint32_t, unsigned)
{
    c->fault = "unknown ASP_CODE callback";
    c->fault_pc = target;
    c->stop = 1;
    return false;
}

void bind_crowd_animation_legacy(const Symbols &) {}

uint32_t crowd_command_address(gsp_t *c, unsigned opcode)
{
    c->c = 0;
    return opcode < std::size(animation_abi::crowd_commands) ? animation_abi::crowd_commands[opcode] : 0;
}

bool defer_crowd_opcode(gsp_t *c, uint32_t pc, unsigned)
{
    c->fault = "unknown CANI command";
    c->fault_pc = pc;
    c->stop = 1;
    return false;
}

bool run_crowd_callback(gsp_t *c, uint32_t target, unsigned caller_slots)
{
    constexpr unsigned saved_registers = A11 - A0 + 1;
    std::array<uint32_t, saved_registers> saved;
    std::copy_n(c->r + A0, saved.size(), saved.begin());
    const auto a14 = c->r[A14];
    // MMTM saves A0 through A11 and A14. The callback adds one return word.
    const bool ok = apply_crowd_prop(c, target, c->r[A13], c->r[A8], caller_slots + saved_registers + 2);
    std::copy(saved.begin(), saved.end(), c->r + A0);
    c->r[A14] = a14;
    return ok;
}

int resume_unknown_crowd_parent(gsp_t *c, uint32_t target)
{
    c->fault = "unknown ANIM_CROWD continuation";
    c->fault_pc = target;
    c->stop = 1;
    return 1;
}

bool write_board_crowd_return(gsp_t *c, uint32_t, uint32_t address, std::optional<uint32_t>)
{
    c->fault = "ANIM_CROWD task has no process slot";
    c->fault_pc = address;
    c->stop = 1;
    return false;
}

bool defer_background_actor(gsp_t *c, uint32_t target)
{
    c->fault = "unknown background animation callback";
    c->fault_pc = target;
    c->stop = 1;
    return false;
}

} // namespace wwf::game
