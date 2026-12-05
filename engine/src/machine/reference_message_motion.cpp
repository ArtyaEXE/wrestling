// LIFEBAR.ASM: ease the end-of-match nameplates into position and slide bonus messages as a group.
#include "game/lifebar.h"
#include "game/mproc.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
constexpr unsigned slide_ticks = 24; // ZIP_SPEED
struct { uint32_t sleep, wake, after_return; } motion;
native::Probe group_part("MOVE_BARS: additional sprite"), no_extra("ZIP_HIM_ON: omitted target"),
              slide_complete("ZIP_HIM_ON: return to caller");

void offset_sprite(gsp_t *c)
{
    auto &r = c->r;
    const auto pos = r[A8] + eq::display::OXVAL;
    r[A2] = gsp_add(c, gsp_ld(c, pos, 1), r[A0], 0);
    gsp_st(c, pos, 1, r[A2]);
}

void distance_step(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_ld(c, r[A8] + eq::display::OXVAL, 1);
    r[A0] = gsp_sra(c, gsp_sub(c, r[A0], r[A1], 0), 3);
}

bool approach_target(gsp_t *c)
{
    distance_step(c);
    offset_sprite(c);
    return true;
}

int slide_end_objects(gsp_t *c)
{
    auto &r = c->r;
    const auto data = r[A13] + eq::mproc::PDATA;
    for (auto [offset, reg] : {std::pair{0x140u, A10}, std::pair{0x100u, A9}}) {
        r[A0] = gsp_ld(c,data + offset,1);
        if (!r[A0]) { native::hit(no_extra); continue; }
        save_register(c, r[A8]);
        r[A8] = r[reg];
        { Frame call(c); approach_target(c); }
        r[A8] = restore_register(c);
    }
    r[A0] = gsp_ld(c, data + 0x120, 1);
    { Frame call(c); approach_target(c); }
    r[A12] -= c->fs[1];
    gsp_st(c, r[A12], 1, r[A3]);
    return sleep(c, motion.sleep, 1, motion.wake);
}

int continue_end_slide(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = gsp_ld(c,r[A12],1);
    set_result_flags(c,r[A3]);
    r[A12] += c->fs[1];
    if (--r[A3]) return slide_end_objects(c);
    native::hit(slide_complete);
    const auto parent = rd_long(c, r[A12]);
    r[A12] += 32;
    r[A7] = motion.after_return;
    if (const auto exit = read_legacy_round_slide_return(parent)) return resume_end_round_slide(c, *exit);
    c->pc = parent;
    return 1;
}
} // namespace

int start_end_slide(gsp_t *c, RoundSlideExit exit, const ProcessTask &)
{
    push_process_return(c, legacy_round_slide_return(exit));
    c->r[A3] = slide_ticks;
    return slide_end_objects(c);
}

bool move_message_parts(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A8]);
    distance_step(c);
    offset_sprite(c);
    // Without a second sprite the original skips all optional parts.
    if (r[A9]) {
        for (auto reg : {A9,A10,A11}) {
            r[A8] = r[reg];
            if (r[A8]) { native::hit(group_part); offset_sprite(c); }
        }
    }
    r[A8] = restore_register(c);
    return true;
}

void move_bonus_message_group(gsp_t *c, const ProcessTask &task, bool entering)
{
    auto &r = c->r;
    const auto target = task.slot + eq::mproc::PDATA + (entering ? 0x100 : 0x120);
    r[A0] = gsp_ld(c, target, 1);
    set_result_flags(c, r[A0]);
    if (!entering) r[A0] = gsp_sla(c, r[A0], 1);
    call_cpp<move_message_parts>(c);
}

bool register_message_motion(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    motion = {s("PRCSLP"), s("LIFEBAR::NOTHING_IN_A9.wake"), s("MOVE_THIS")};
    const auto start = s("ZIP_HIM_ON"), bars = s("MOVE_BARS"), part = s("MOVE_THIS_PART");
    if (!error.empty()) return false;
    if (!register_native_entry(start, [](gsp_t *c){ c->r[A3] = slide_ticks; return slide_end_objects(c); },"ZIP_HIM_ON") ||
        !register_native_entry(motion.wake, continue_end_slide,"ZIP_HIM_ON: next tick") ||
        !register_native_entry(motion.after_return, [](gsp_t *c){ approach_target(c); return returns(c); },"MOVE_THIS") ||
        !register_native_entry(bars, [](gsp_t *c){ move_message_parts(c); return returns(c); },"MOVE_BARS") ||
        !register_native_entry(part, [](gsp_t *c){ offset_sprite(c); return returns(c); },"MOVE_THIS_PART")) {
        error = "cannot register message motion";
        return false;
    }
    return true;
}
} // namespace wwf::game
