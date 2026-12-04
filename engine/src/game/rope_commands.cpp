// ROPES.ASM selects an action for one rope bank and transfers its process to the new script.
#include "game/integer_math.h"
#include "game/ropes.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace R=eq::ropes_asm;
namespace G=eq::game;
namespace P=eq::mproc;
struct { uint32_t banks,table,single_spring,double_spring,wake; } commands;
native::Probe missing("rope_command: no script for it"), absent("rope_command: no rope process"),
    spring("rope_command: side spring"), bounce("rope_command: up-down shake"),
    started("rope_command: transfer"), high("set_rope_z: high"), normal("set_rope_z: normal");
native::Probe direct_side_bounce("rope_command: side bounce restarted the task directly");

bool start_action(gsp_t *c)
{
    auto &r=c->r;
    const auto bank=r[A0], command=r[A1];
    r[A5]=bank*32*G::ROPE_COMMANDS;
    r[A14]=command*32;
    r[A4]=gsp_ld(c,gsp_add(c,commands.table+r[A5],r[A14],0),1);
    set_result_flags(c,r[A4]);
    if (!r[A4]) { native::hit(missing); return true; }
    r[A5]=gsp_ld(c,gsp_add(c,bank*32,commands.banks,0),1);
    set_result_flags(c,r[A5]);
    if (!r[A5]) { native::hit(absent); return true; }
    if (r[A4]==commands.single_spring || r[A4]==commands.double_spring) {
        native::hit(spring);
        for (;;) {
            r[A14]=gsp_ld(c,r[A4],1);
            r[A4]+=c->fs[1];
            gsp_sub(c,r[A3],r[A14],0);
            if (c->n ^ c->v) break;
            r[A4]+=32*6;
        }
        r[A4]=gsp_ld(c,gsp_add(c,r[A4],r[A2]*32,0),1);
    } else if (command==G::ROPE_BOUNCEUD) {
        native::hit(bounce);
        r[A4]=gsp_ld(c,gsp_add(c,r[A4],r[A2]*32,0),1);
    }
    native::hit(started);
    gsp_st(c,r[A5]+P::PDATA,1,r[A4]); // ROPE_ACTION is the first long in the rope's process data.
    r[A1]=rd_word(c,r[A5]+P::PROCID);
    r[A7]=commands.wake;
    r[A8]=gsp_ld(c,r[A5]+P::PA8,1);
    r[A9]=gsp_ld(c,r[A5]+P::PA9,1);
    r[A10]=gsp_ld(c,r[A5]+P::PA10,1);
    r[A11]=gsp_ld(c,r[A5]+P::PA11,1);
    r[A0]=r[A5];
    return call_cpp<transfer_process>(c);
}
}

bool send_rope_command(gsp_t *c)
{
    auto &r=c->r;
    for (int reg : {A0,A1,A2,A3,A4,A7,A10}) gsp_push(c,r[reg]);
    if (!start_action(c)) return false;
    for (int reg : {A10,A7,A4,A3,A2,A1,A0}) r[reg]=gsp_pop(c);
    return true;
}

bool try_bounce_side_rope(gsp_t *c, uint32_t bank)
{
    if (c->fs[0] != 16 || c->fs[1] != 32) return false;
    const auto script = rd_long(c, commands.table + 32 * (bank * G::ROPE_COMMANDS + G::ROPE_BOUNCEIO));
    if (!script) { native::hit(missing); return true; }
    const auto slot = rd_long(c, commands.banks + 32 * bank);
    if (!slot) { native::hit(absent); return true; }
    if (script == commands.single_spring || script == commands.double_spring) return false;

    const auto rope = load_process_locals(c, slot);
    if (!try_restart_process(c, slot, rd_word(c, slot + P::PROCID), commands.wake, rope)) return false;
    wr_long(c, slot + P::PDATA, script);
    // The original restores A10 but leaves the other three rope locals in the caller.
    publish_process_locals(c, {rope.a8, rope.a9, current_process_locals(c).a10, rope.a11});
    native::hit(started);
    native::hit(direct_side_bounce);
    return true;
}

ArenaRopeBounce bounce_arena_rope(gsp_t *c, uint32_t bank, uint32_t blocked_directions,
                                 bool holding, bool original_caller)
{
    auto &r = c->r;
    const auto a0 = r[A0], a5 = r[A5];
    const uint32_t saved = holding ? 64 : 0;
    r[A7] = blocked_directions;
    // The board and diagnostic trap can observe the saved arguments' depth.
    r[SP] -= saved;
    const bool direct = !original_caller && c->running_slice == GSP_DIRECT_TASK && r[A3] != 0x211 &&
                        try_bounce_side_rope(c, bank);
    const bool moved = direct || call_cpp<send_rope_command>(c, {{A0, bank}, {A2, 1}, {A1, G::ROPE_BOUNCEIO}});
    const bool ok = moved && play_fixed_sound(c, 0x3C);
    r[SP] += saved;
    if (holding) {
        r[A0] = a0;
        r[A5] = a5;
    }
    return {r[A7], ok};
}

bool shake_all_ropes(gsp_t *c)
{
    c->r[A1] = G::ROPE_BOUNCEUD;
    c->r[A2] = 2;
    set_result_flags(c,G::ROPE_FRONT);
    for (auto bank : {G::ROPE_FRONT,G::ROPE_BACK,G::ROPE_LEFT,G::ROPE_RIGHT})
        if (!call_cpp<send_rope_command>(c,{{A0,bank}})) return false;
    return true;
}

bool set_rope_depth(gsp_t *c)
{
    auto &r=c->r;
    save_register(c,r[A4]);
    r[A0]+=R::PDBLKSTART;
    r[A14]=R::PDBLKSIZ;
    r[A1] = low_product(c, r[A1], r[A14]);
    r[A0]+=r[A1];
    r[A3]=gsp_ld(c,r[A0],1);
    r[A4]=gsp_ld(c,r[A0]+R::PD_OBJ2,1);
    r[A0]=0x15a9; // ROPES.ASM high depth
    gsp_sub(c,r[A2],G::RZ_HIGH,0);
    if (!c->z) { native::hit(normal); r[A0]=rd_word(c,r[A3]+eq::display::OZPOS); set_result_flags(c,r[A0]); }
    else native::hit(high);
    gsp_st(c,r[A4]+eq::display::OZPOS,0,r[A0]);
    r[A4]=restore_register(c);
    return true;
}

void bind_rope_commands(const Symbols &s)
{
    bind_process_lists(s);
    commands={s("front_rproc"),s("__blk73#command_table"),s("__blk73#sspring"),s("__blk73#dspring"),s("new_command_wake")};
}

bool register_rope_commands(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_rope_commands(s);
    const auto cmd=s("rope_command"), z=s("set_rope_z"), shake=s("shake_all_ropes");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(shake,[](gsp_t *c){return shake_all_ropes(c) ? returns(c) : 1;},"shake_all_ropes") ||
        !gsp_native_register_entry(cmd,[](gsp_t *c){return send_rope_command(c) ? returns(c) : 1;},"rope_command") ||
        !gsp_native_register_entry(z,[](gsp_t *c){set_rope_depth(c); return returns(c);},"set_rope_z")) {
        error="cannot register rope commands";
        return false;
    }
    return true;
}
}
