#include "game/animation_legacy.h"
#include "game/mproc.h"

namespace wwf::game {
namespace {
uint32_t commands, zip, particle_commands;

uint32_t current_handler(gsp_t *c) { return c->r[A0] ? c->r[A0] : zip; }
} // namespace

void bind_animation_legacy(const Symbols &s)
{
    commands = s("__blk185#ani_commands");
    zip = s("_ani_zip");
}

uint32_t animation_command_address(gsp_t *c, unsigned opcode)
{
    return rd_long(c, gsp_add(c, commands, 32 * opcode, 0));
}

bool defer_unknown_animation_opcode(gsp_t *c, unsigned opcode, uint32_t)
{
    c->r[A0] = animation_command_address(c, opcode);
    return true;
}

bool call_legacy_animation_opcode(gsp_t *c, int depth)
{
    return call(c, current_handler(c), {}, depth);
}

int jump_legacy_animation_opcode(gsp_t *c)
{
    c->pc = current_handler(c);
    return 1;
}

bool call_unknown_animation_callback(gsp_t *c, uint32_t target)
{
    return call(c, target);
}

void bind_particle_animation_legacy(const Symbols &s) { particle_commands = s("__blk574#ani_commands"); }

uint32_t particle_command_address(gsp_t *c, unsigned opcode)
{
    return rd_long(c, gsp_add(c, particle_commands, opcode * 32, 0));
}

bool call_unknown_particle_callback(gsp_t *c, uint32_t target, uint32_t particle, uint32_t sprite,
                                    unsigned caller_slots)
{
    if (!caller_slots) return call(c, target, {{A8, sprite}});
    const ActorFrame actor(c, particle, caller_slots);
    return call(c, target, {{A8, sprite}});
}

} // namespace wwf::game
