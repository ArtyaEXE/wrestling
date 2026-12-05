#include "game/animation_legacy.h"
#include "game/mproc.h"

namespace wwf::game {
namespace {
uint32_t commands, zip, particle_commands, crowd_commands, crowd_callback_return;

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

void bind_crowd_animation_legacy(const Symbols &s)
{
    crowd_commands = s("__blk5#cani_commands");
    crowd_callback_return = s("CROWD::__blk5#_CODE.after_a0");
}

uint32_t crowd_command_address(gsp_t *c, unsigned opcode)
{
    return gsp_ld(c, gsp_add(c, opcode * 32, crowd_commands, 0), 1);
}

bool defer_crowd_opcode(gsp_t *c, uint32_t, unsigned caller_slots)
{
    const auto sp = c->r[SP];
    if (caller_slots) {
        c->r[SP] -= (caller_slots - 1) * 32;
        gsp_push(c, kGspBack);
    }
    const bool ok = jump(c, c->r[A14]);
    if (ok) c->r[SP] = sp;
    return ok;
}

bool run_crowd_callback(gsp_t *c, uint32_t target, unsigned caller_slots)
{
    const auto sp = c->r[SP];
    if (caller_slots) {
        c->r[SP] -= (caller_slots - 1) * 32;
        gsp_push(c, kGspBack);
    }
    for (int reg : {A0,A1,A2,A3,A4,A5,A6,A7,A8,A9,A10,A11,A14}) gsp_push(c, c->r[reg]);
    gsp_push(c, crowd_callback_return);
    if (!gsp_run_until(c, target, crowd_callback_return)) return false;
    for (int reg : {A14,A11,A10,A9,A8,A7,A6,A5,A4,A3,A2,A1,A0}) c->r[reg] = gsp_pop(c);
    c->r[SP] = sp;
    return true;
}

int resume_unknown_crowd_parent(gsp_t *c, uint32_t target)
{
    c->pc = target;
    return 1;
}

bool write_board_crowd_return(gsp_t *c, uint32_t stack, uint32_t address, std::optional<uint32_t> argument)
{
    wr_long(c, stack, address);
    if (argument) wr_long(c, stack + 32, *argument);
    return true;
}

bool defer_background_actor(gsp_t *c, uint32_t target) { return jump(c, target); }

} // namespace wwf::game
