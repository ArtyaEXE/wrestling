// Select the rope bank's script and restart the existing task.
#include "game/rope_command_entries.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace rope_command {
Tables commands;
native::Probe missing("rope_command: no script for it"), absent("rope_command: no rope process"),
    spring("rope_command: side spring"), bounce("rope_command: up-down shake"),
    started("rope_command: transfer"), high("set_rope_z: high"), normal("set_rope_z: normal");
}
namespace {
namespace R = eq::ropes_asm;
namespace G = eq::game;
namespace P = eq::mproc;
using namespace rope_command;
native::Probe direct_side_bounce("rope_command: side bounce restarted the task directly");
}

bool apply_rope_command(gsp_t *c, const RopeCommand &command)
{
    const auto row = commands.table + 32 * (command.bank * G::ROPE_COMMANDS + command.operation);
    auto script = rd_long(c, row);
    if (!script) { native::hit(missing); return true; }

    const auto slot = rd_long(c, commands.banks + 32 * command.bank);
    if (!slot) { native::hit(absent); return true; }

    if (script == commands.single_spring || script == commands.double_spring) {
        native::hit(spring);
        const auto position = static_cast<int32_t>(command.spring_position.value_or(0));
        // Each spring lane starts with its exclusive upper edge, followed by six variants.
        while (position >= static_cast<int32_t>(rd_long(c, script))) script += 32 * 7;
        script = rd_long(c, script + 32 * (1 + command.variant));
    } else if (command.operation == G::ROPE_BOUNCEUD) {
        native::hit(bounce);
        script = rd_long(c, script + 32 * command.variant);
    }

    const auto locals = load_process_locals(c, slot);
    if (!try_restart_process(c, slot, rd_word(c, slot + P::PROCID), commands.wake, locals)) return false;
    wr_long(c, slot + P::PDATA, script);
    // Other registered tasks can still observe the three locals left by the original command.
    publish_process_locals(c, {locals.a8, locals.a9, current_process_locals(c).a10, locals.a11});
    native::hit(started);
    if (command.operation == G::ROPE_BOUNCEIO) native::hit(direct_side_bounce);
    return true;
}

bool try_bounce_side_rope(gsp_t *c, uint32_t bank)
{
    return apply_rope_command(c, {bank, G::ROPE_BOUNCEIO, 1, std::nullopt});
}

void apply_rope_depth(gsp_t *c, uint32_t slot, uint32_t segment, uint32_t mode)
{
    const auto piece = slot + R::PDBLKSTART + segment * R::PDBLKSIZ;
    const auto upper = rd_long(c, piece);
    const auto lower = rd_long(c, piece + R::PD_OBJ2);
    const bool raised = mode == G::RZ_HIGH;
    native::hit(raised ? high : normal);
    const auto depth = raised ? 0x15a9 : rd_word(c, upper + eq::display::OZPOS);
    wr_word(c, lower + eq::display::OZPOS, depth);
}

void bind_rope_commands(const Symbols &s)
{
    bind_process_lists(s);
    commands = {s("front_rproc"), s("__blk73#command_table"), s("__blk73#sspring"), s("__blk73#dspring"),
                s("new_command_wake")};
}

} // namespace wwf::game
