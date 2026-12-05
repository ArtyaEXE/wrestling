#include "game/animation_legacy.h"
#include "xlat/fighter_animation.inc"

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

} // namespace wwf::game
