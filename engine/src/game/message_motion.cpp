#include "game/lifebar.h"
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
bool resume_end_round_slide(gsp_t *c, uint32_t parent);

namespace {
constexpr uint32_t slide_ticks = 24;
constexpr uint32_t third_target = 0x140, text_target = 0x100, bar_target = 0x120;
constexpr auto position = eq::display::OXVAL;
struct { uint32_t sleep, wake, after_return; } motion;
native::Probe group_part("MOVE_BARS: additional sprite"), no_extra("ZIP_HIM_ON: omitted target"),
              slide_complete("ZIP_HIM_ON: return to caller");

uint32_t distance_step(gsp_t *c, uint32_t sprite, uint32_t target)
{
    return static_cast<uint32_t>(static_cast<int32_t>(target - rd_long(c, sprite + position)) >> 3);
}

void offset_sprite(gsp_t *c, uint32_t sprite, uint32_t delta)
{
    wr_long(c, sprite + position, rd_long(c, sprite + position) + delta);
}

int slide_round_objects(gsp_t *c, const ProcessTask &task, uint32_t remaining)
{
    const auto data = task.slot + eq::mproc::PDATA;
    for (auto [offset, sprite] : {std::pair{third_target, task.locals.a10}, std::pair{text_target, task.locals.a9}}) {
        const auto target = rd_long(c, data + offset);
        if (target) offset_sprite(c, sprite, distance_step(c, sprite, target));
        else native::hit(no_extra);
    }
    const auto bar = task.locals.a8;
    offset_sprite(c, bar, distance_step(c, bar, rd_long(c, data + bar_target)));
    save_process_word(c, remaining);
    return sleep_task(c, motion.sleep, 1, motion.wake, task.locals);
}

int advance_round_objects(gsp_t *c)
{
    const auto remaining = restore_process_word(c) - 1;
    const auto task = read_process_task(c);
    if (remaining) return slide_round_objects(c, task, remaining);
    native::hit(slide_complete);
    const auto continuation = restore_process_word(c);
    if (resume_end_round_slide(c, continuation)) return 1;
    return resume_original_process(c, continuation, motion.after_return);
}

// The address entries expose arithmetic results to the original's caller.
void original_step(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_ld(c, r[A8] + position, 1);
    r[A0] = gsp_sra(c, gsp_sub(c, r[A0], r[A1], 0), 3);
}

void original_offset(gsp_t *c, uint32_t sprite)
{
    c->r[A2] = gsp_add(c, gsp_ld(c, sprite + position, 1), c->r[A0], 0);
    gsp_st(c, sprite + position, 1, c->r[A2]);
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

int start_end_slide(gsp_t *c, uint32_t continuation, const ProcessTask &task)
{
    save_process_word(c, continuation);
    return slide_round_objects(c, task, slide_ticks);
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
        {s("ZIP_HIM_ON"), [](gsp_t *c) { return slide_round_objects(c, read_process_task(c), slide_ticks); }},
        {motion.wake, advance_round_objects},
        {motion.after_return, [](gsp_t *c) { original_step(c); original_offset(c, c->r[A8]); return returns(c); }},
        {s("MOVE_BARS"), original_group},
        {s("MOVE_THIS_PART"), [](gsp_t *c) { original_offset(c, c->r[A8]); return returns(c); }},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (gsp_native_register_entry(address, entry, "message motion")) continue;
        error = "cannot register message motion";
        return false;
    }
    return true;
}
} // namespace wwf::game
