#include "game/lifebar.h"
#include "game/mproc.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "game/native_entries.h"
#include "game/execution.h"
#include "game/state_access.h"

namespace wwf::game {
namespace {
constexpr uint32_t slide_ticks = 24;
constexpr uint32_t third_target = 0x140, text_target = 0x100, bar_target = 0x120;
constexpr auto position = eq::display::OXVAL;
struct { uint32_t sleep, wake, after_return; } motion;
native::Probe group_part("MOVE_BARS: additional sprite"), no_extra("ZIP_HIM_ON: omitted target"),
              slide_complete("ZIP_HIM_ON: return to caller"),
              imported("ZIP_HIM_ON: imported board continuation");

uint32_t distance_step(gsp_t *c, uint32_t sprite, uint32_t target)
{
    return static_cast<uint32_t>(static_cast<int32_t>(target - rd_long(c, sprite + position)) >> 3);
}

void offset_sprite(gsp_t *c, uint32_t sprite, uint32_t delta)
{
    wr_long(c, sprite + position, rd_long(c, sprite + position) + delta);
}

int slide_round_objects(gsp_t *c, const ProcessTask &task)
{
    const auto data = task.slot + eq::mproc::PDATA;
    for (auto [offset, sprite] : {std::pair{third_target, task.locals.a10}, std::pair{text_target, task.locals.a9}}) {
        const auto target = rd_long(c, data + offset);
        if (target) offset_sprite(c, sprite, distance_step(c, sprite, target));
        else native::hit(no_extra);
    }
    const auto bar = task.locals.a8;
    offset_sprite(c, bar, distance_step(c, bar, rd_long(c, data + bar_target)));
    return sleep_task(c, motion.sleep, 1, motion.wake, task.locals);
}

bool slide_stack_contains(uint32_t stack, unsigned words)
{
    return !(stack & 31) && stack >= machine::kRamBase && stack <= machine::kRamEnd - words * 32;
}

int invalid_slide(gsp_t *c)
{
    fault(c, program_counter(c), "invalid end-of-round slide continuation");
    return 1;
}

int begin_slide(gsp_t *c, const ProcessTask &task, RoundSlideExit exit, unsigned reserve)
{
    auto *slot = process_slot(c, task.slot);
    // Preserve the process stack position used by board snapshots. Only serialization writes its words.
    const auto stack = c->r[A12] - reserve * 32;
    if (!slot || !slide_stack_contains(stack, 2)) return invalid_slide(c);
    c->r[A12] = stack;
    slot->round_slide = RoundSlideContinuation{exit, slide_ticks};
    return slide_round_objects(c, task);
}

int begin_saved_slide(gsp_t *c)
{
    const auto stack = c->r[A12];
    if (!slide_stack_contains(stack, 1)) return invalid_slide(c);
    const auto exit = read_legacy_round_slide_return(rd_long(c, stack));
    if (!exit) return invalid_slide(c);
    return begin_slide(c, read_process_task(c), *exit, 1);
}

int advance_round_objects(gsp_t *c)
{
    const auto task = read_process_task(c);
    auto *slot = process_slot(c, task.slot);
    if (!slot) return invalid_slide(c);
    auto &slide = slot->round_slide;
    if (!slide) {
        const auto stack = c->r[A12];
        if (!slide_stack_contains(stack, 2)) return invalid_slide(c);
        const auto ticks = rd_long(c, stack);
        const auto exit = read_legacy_round_slide_return(rd_long(c, stack + 32));
        if (!exit || !ticks || ticks > slide_ticks) return invalid_slide(c);
        slide = RoundSlideContinuation{*exit, ticks};
        native::hit(imported);
    }
    if (--slide->ticks) return slide_round_objects(c, task);
    native::hit(slide_complete);
    const auto exit = slide->exit;
    slide.reset();
    c->r[A12] += 64;
    return resume_end_round_slide(c, exit);
}

// The address entries expose arithmetic results to the original's caller.
void original_step(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = load_field(c, r[A8] + position, 1);
    r[A0] = gsp_sra(c, gsp_sub(c, r[A0], r[A1], 0), 3);
}

void original_offset(gsp_t *c, uint32_t sprite)
{
    c->r[A2] = gsp_add(c, load_field(c, sprite + position, 1), c->r[A0], 0);
    store_field(c, sprite + position, 1, c->r[A2]);
}

int original_group(gsp_t *c)
{
    const auto parts = current_process_locals(c);
    original_step(c);
    original_offset(c, parts.a8);
    if (parts.a9) {
        for (auto sprite : {parts.a9, parts.a10, parts.a11}) {
            if (!sprite) continue;
            native::hit(group_part);
            original_offset(c, sprite);
        }
    }
    set_result_flags(c, parts.a8);
    return returns(c);
}
} // namespace

int start_end_slide(gsp_t *c, RoundSlideExit exit, const ProcessTask &task)
{
    return begin_slide(c, task, exit, 2);
}

void move_bonus_message_group(gsp_t *c, const ProcessTask &task, bool entering)
{
    auto target = rd_long(c, task.slot + eq::mproc::PDATA + (entering ? text_target : bar_target));
    if (!entering) target <<= 1;
    const auto &parts = task.locals;
    const auto delta = distance_step(c, parts.a8, target);
    offset_sprite(c, parts.a8, delta);
    // In this group an absent second sprite suppresses the optional parts as well.
    if (!parts.a9) return;
    for (auto sprite : {parts.a9, parts.a10, parts.a11}) {
        if (!sprite) continue;
        native::hit(group_part);
        offset_sprite(c, sprite, delta);
    }
}

bool register_message_motion(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    motion = {s("PRCSLP"), s("LIFEBAR::NOTHING_IN_A9.wake"), s("MOVE_THIS")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("ZIP_HIM_ON"), begin_saved_slide},
        {motion.wake, advance_round_objects},
        {motion.after_return, [](gsp_t *c) { original_step(c); original_offset(c, c->r[A8]); return returns(c); }},
        {s("MOVE_BARS"), original_group},
        {s("MOVE_THIS_PART"), [](gsp_t *c) { original_offset(c, c->r[A8]); return returns(c); }},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (register_native_entry(address, entry, "message motion")) continue;
        error = "cannot register message motion";
        return false;
    }
    return true;
}
} // namespace wwf::game
