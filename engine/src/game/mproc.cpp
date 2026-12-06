// MPROC.ASM: a sleeping process keeps its resume PC, four locals and its own stack pointer in its slot.
#include "game/mproc.h"
#include "game/dirq.h"
#include "game/objects.h"
#include "machine/machine.h"
#include "game/cmos.h"
#include "game/sound_tick.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"
#include "game/execution.h"
#include "game/state_access.h"
#include "game/presentation_state.h"

namespace wwf::game {
namespace {
namespace P = eq::mproc;
struct { uint32_t active, free, special_free, normal_start, special_start, error; } lists;
native::Probe asleep("PRCSLP: a process sleeps"), waiting("prcd1: a process still asleep"),
    awake("prcd1: a process wakes (jump a7)"), end_of_list("prcd1: end of the list"),
    dying("SUCIDE: a process dies"), special("SUCIDE: a special process"), missing("SUCIDE: not found");

native::Probe found_process("EXISTP: found"), missing_process("EXISTP: none");
native::Probe created("GETPRC: a process"), exhausted("GETPRC: none free"), inserted_before("GETPRC_INSERT: before parent"),
    parent_missing("GETPRC_INSERT: parent missing"), transfer("XFERPROC"), large_stack("XFERPROC: a super process"),
    bad_wake("XFERPROC: wake below ROM"), animation_child("animation: child created without a CPU stack frame");
struct { uint32_t state, switches, octopus_window, countdown, octopus, audit; } timer;
native::Probe timer_tick("L_TIMER"), attract_tick("L_TIMER: attract: octopus check"),
    octopus_page("L_TIMER: create octopus page"), audit_update("L_TIMER: create audit update");
struct { uint32_t objects, wait, sleep, loop_sleep, die; } queue;
native::Probe dispatch("process_dispatch"), swapped("process_dispatch: sort: swap"),
    another_pass("process_dispatch: sort again"), display_wait("process_dispatch: waiting for the display interrupt");
struct { uint32_t after_dispatch, random, count; } main_loop;
native::Probe main_tick("mainlp: a tick"), main_error("mainlp: process pointer still set");
native::Probe direct_wake("scheduler: direct C++ process wake"), deferred_wake("scheduler: wake via CPU dispatch");
native::Probe loop_yield("scheduler: task returned a loop sleep"), end_yield("scheduler: task returned completion");
native::Probe native_sleep_request("scheduler: task returned its wake without the CPU stack");
native::Probe direct_sleep("scheduler: task slept directly"), direct_end("scheduler: task ended directly");
bool can_resume_task(const gsp_t *c)
{
    return c->running_slice == GSP_FRAME_SLICE && c->budget > 0 && !c->stop && !gsp_irq_ready(c) && !c->trace && !c->block_profile;
}

native::Probe frame_end("frame: process queue completed directly"), frame_resume("frame: resumed queue after display interrupt");
enum class Allocation { after, before, special };

ProcessSlot *stored_process(gsp_t *c, uint32_t slot)
{
    return process_slot(c, slot);
}

uint32_t load_link(gsp_t *c, uint32_t address)
{
    if (const auto *link = process_link(c, address)) return *link;
    return rd_long(c, address);
}

void store_link(gsp_t *c, uint32_t address, uint32_t next)
{
    if (auto *link = process_link(c, address)) *link = next;
    else wr_long(c, address, next);
}

void save_context(gsp_t *c, uint32_t slot)
{
    if (auto *task = stored_process(c, slot)) {
        const auto &r = c->r;
        task->context = {r[A12], r[A11], r[A10], r[A9], r[A8], r[A7]};
        return;
    }
    for (int reg = A7; reg <= A12; ++reg)
        wr_long(c, slot + P::PWAKE - 32 * (reg - A7), c->r[reg]);
}

struct ChildContext {
    uint32_t wake, a8, a9, a10, a11;
};

uint32_t store_child_context(gsp_t *c, uint32_t slot, uint32_t id, const ChildContext &child, uint32_t stack,
                             unsigned field_bits)
{
    auto *task = stored_process(c, slot);
    if (task) {
        task->clear_continuations();
        task->context = {stack, child.a11, child.a10, child.a9, child.a8, child.wake};
        if (field_bits == 16) {
            task->id = static_cast<uint16_t>(id);
            task->ticks = 1;
            return slot + P::PROCID;
        }
    } else {
        wr_long(c, slot + P::PWAKE, child.wake);
        wr_long(c, slot + P::PA8, child.a8);
        wr_long(c, slot + P::PA9, child.a9);
        wr_long(c, slot + P::PA10, child.a10);
        wr_long(c, slot + P::PA11, child.a11);
        wr_long(c, slot + P::PSPTR, stack);
    }
    const auto period = slot + P::PSPTR - field_bits;
    write_raw(c, period, field_bits, 1);
    write_raw(c, period - field_bits, field_bits, id);
    return period - field_bits;
}

void write_child_context(gsp_t *c, uint32_t slot, uint32_t id, const ChildContext &child)
{
    auto &r = c->r;
    auto stack = slot + P::SPRCSIZ;
    gsp_sub(c, slot, lists.special_start, 0);
    if (static_cast<int32_t>(slot) < static_cast<int32_t>(lists.special_start))
        stack = gsp_add(c, stack, P::PRCSIZ - P::SPRCSIZ, 0);
    else native::hit(large_stack);
    r[A14] = store_child_context(c, slot, id, child, stack, c->fs[0]);
}

bool initialize_process(gsp_t *c)
{
    auto &r = c->r;
    gsp_sub(c, r[A7], eq::sys::ROM, 0);
    if (r[A7] < eq::sys::ROM) {
        native::hit(bad_wake);
        return report_error(c, lists.error, 7);
    }
    write_child_context(c, r[A0], r[A1], {r[A7], r[A8], r[A9], r[A10], r[A11]});
    return true;
}

void link_child(gsp_t *c, uint32_t previous, uint32_t slot)
{
    store_link(c, slot, load_link(c, previous));
    store_link(c, previous, slot);
}

bool restore_creator_stack(gsp_t *c)
{
    c->r[A12] = c->r[B0];
    GSP_NZ(c, c->r[A12]);
    c->v = 0;
    return true;
}

bool allocate_process(gsp_t *c, Allocation kind, std::optional<uint32_t> exhausted_caller = std::nullopt)
{
    auto &r = c->r;
    native::hit(created);
    r[B0] = r[A12]; // MPROC keeps the creator's process stack here while building the child's context.
    const auto free_list = kind == Allocation::special ? lists.special_free : lists.free;
    const auto slot = load_link(c, free_list);
    r[A0] = slot;
    if (!slot) {
        native::hit(exhausted);
        const bool reported = exhausted_caller ? report_error_from(c, lists.error, 4, *exhausted_caller)
                                               : report_error(c, lists.error, 4, 2);
        return reported && restore_creator_stack(c);
    }
    r[A14] = load_link(c, slot);
    store_link(c, free_list, r[A14]);
    auto previous = r[A13];
    if (kind == Allocation::before) {
        previous = lists.active;
        auto next = load_link(c, previous);
        while (gsp_sub(c, next, r[A13], 0)) {
            previous = next;
            next = load_link(c, previous);
            if (!next) {
                // GETPRC_INSERT has already taken the slot when the parent cannot be found.
                native::hit(parent_missing);
                return restore_creator_stack(c);
            }
        }
        native::hit(inserted_before);
    }
    link_child(c, previous, slot);
    return initialize_process(c) && restore_creator_stack(c);
}

void store_sleep(gsp_t *c)
{
    native::hit(asleep);
    const auto slot = c->r[A13];
    const auto end = gsp_add(c, slot, P::PDATA, 0);
    save_context(c, slot);
    c->r[A1] = end - 6 * 32 - c->fs[0];
    if (auto *task = stored_process(c, slot); task && c->fs[0] == 16) task->ticks = static_cast<uint16_t>(c->r[A0]);
    else store_field(c, c->r[A1], 0, c->r[A0]);
}

int save_sleep(gsp_t *c)
{
    store_sleep(c);
    dispatch_next(c);
    return 1;
}

int sleep_after_call(gsp_t *c)
{
    c->r[A7] = pop_word(c);
    return save_sleep(c);
}

native::Probe kill_one("KILL: one process"), kill_absent("KILL: process not found"),
    kill_class("KILALL: remove a class"), protected_pid("KILALL: protected ID"), keep_self("KILALL: current process");

void release_slot(gsp_t *c, uint32_t link, uint32_t slot, uint32_t &scratch, bool postincrement)
{
    if (auto *task = stored_process(c, slot)) task->clear_continuations();
    store_link(c, link, load_link(c, slot));
    gsp_sub(c, slot, lists.special_start, 0);
    const bool is_special = static_cast<int32_t>(slot) >= static_cast<int32_t>(lists.special_start);
    const auto free_list = is_special ? lists.special_free : lists.free;
    scratch = load_link(c, free_list);
    store_link(c, slot, scratch);
    // SUCIDE and KILL postincrement the slot pointer while linking. The class walk uses a separate pointer.
    if (postincrement) scratch = gsp_sub(c, slot + c->fs[1], 32, 0);
    store_link(c, free_list, postincrement ? scratch : slot);
}

bool remove_class(gsp_t *c, bool include_protected)
{
    native::hit(kill_class);
    auto &r = c->r;
    // MPROC saves the callerР В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р Р†Р вЂљРІвЂћСћР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р В РІР‚В Р В Р’В Р Р†Р вЂљРЎв„ўР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р Р†Р вЂљРІвЂћСћР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р’В Р Р†Р вЂљР’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р РЋРІвЂћСћР В Р’В Р В Р вЂ№Р В Р вЂ Р Р†Р вЂљРЎвЂєР РЋРЎвЂєР В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р’В Р Р†Р вЂљР’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р РЋРІвЂћСћР В Р’В Р В Р вЂ№Р В Р вЂ Р В РІР‚С™Р РЋРІР‚СњР В Р’В Р вЂ™Р’В Р В Р’В Р В РІР‚в„–Р В Р’В Р В Р вЂ№Р В Р вЂ Р В РІР‚С™Р РЋРІР‚Сњs two scratch registers in B0/B1 for the class walk.
    r[B0] = r[A2];
    r[B0 + 1] = r[A3];
    if (include_protected) r[A0] = gsp_sext(r[A0], c->fs[0]);
    else r[A1] = gsp_zext(r[A1], c->fs[0]);
    r[A0] &= ~r[A1];

    auto link = lists.active;
    while (const auto slot = load_link(c, link)) {
        r[A14] = read_process_id(c, slot);
        if (!include_protected && static_cast<int32_t>(r[A14]) < 0) {
            native::hit(protected_pid);
        } else {
            r[A14] &= ~r[A1];
            if (!gsp_sub(c, r[A14], r[A0], 0)) {
                if (gsp_sub(c, r[A13], slot, 0)) {
                    release_slot(c, link, slot, r[A14], false);
                    continue; // The next candidate now follows the same predecessor.
                }
                native::hit(keep_self);
            }
        }
        link = slot;
    }
    GSP_NZ(c, r[A3]); // Restoring the callerР В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р Р†Р вЂљРІвЂћСћР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р В РІР‚В Р В Р’В Р Р†Р вЂљРЎв„ўР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р Р†Р вЂљРІвЂћСћР В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р’В Р Р†Р вЂљР’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р РЋРІвЂћСћР В Р’В Р В Р вЂ№Р В Р вЂ Р Р†Р вЂљРЎвЂєР РЋРЎвЂєР В Р’В Р вЂ™Р’В Р В РІР‚в„ўР вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р вЂ™Р’В Р В Р’В Р вЂ™Р’В Р В Р’В Р Р†Р вЂљР’В Р В Р’В Р вЂ™Р’В Р В Р вЂ Р В РІР‚С™Р РЋРІвЂћСћР В Р’В Р В Р вЂ№Р В Р вЂ Р В РІР‚С™Р РЋРІР‚СњР В Р’В Р вЂ™Р’В Р В Р’В Р В РІР‚в„–Р В Р’В Р В Р вЂ№Р В Р вЂ Р В РІР‚С™Р РЋРІР‚Сњs A3 sets the final flags.
    c->v = 0;
    return true;
}

bool unlink_current_process(gsp_t *c)
{
    native::hit(dying);
    const auto current = c->r[A13];
    auto link = lists.active;
    for (;;) {
        c->r[A2] = link;
        const auto slot = load_link(c, link);
        c->r[A1] = slot;
        if (!slot) {
            native::hit(missing);
            if (!report_error(c, lists.error, 5)) return false;
            c->r[A13] = lists.active;
            break;
        }
        if (gsp_sub(c, current, slot, 0) == 0) {
            if (static_cast<int32_t>(slot) >= static_cast<int32_t>(lists.special_start)) native::hit(special);
            release_slot(c, link, slot, c->r[A1], true);
            c->r[A13] = link;
            break;
        }
        link = slot;
    }
    return true;
}

int end_process(gsp_t *c)
{
    if (unlink_current_process(c)) dispatch_next(c);
    return 1;
}

uint32_t lifecycle_entry(TaskExit kind)
{
    switch (kind) {
    case TaskExit::sleep: return queue.sleep;
    case TaskExit::loop_sleep: return queue.loop_sleep;
    case TaskExit::end: return queue.die;
    }
    return 0;
}

void materialize_task_yield(gsp_t *c, TaskYield yield)
{
    if (yield.kind == TaskExit::sleep) push_word(c, yield.wake);
    if (yield.kind == TaskExit::loop_sleep) c->r[A7] = yield.wake;
    set_program_counter(c, lifecycle_entry(yield.kind));
}

bool finish_task_yield(gsp_t *c)
{
    auto &frame = machine::machine_of(c)->process_frame;
    const auto request = frame.yielded;
    frame.yielded.reset();
    if (request) restore_legacy_walk_operands(c, request->walk);
    const auto yield = request ? lifecycle_entry(request->kind) : program_counter(c);
    if (yield != queue.sleep && yield != queue.loop_sleep && yield != queue.die) return false;
    const auto handler = yield == queue.die ? end_process : (yield == queue.sleep ? sleep_after_call : save_sleep);
    auto *entry = can_resume_task(c) ? find_native_entry(yield) : nullptr;
    if (!entry || entry->fn != handler) {
        if (request) materialize_task_yield(c, *request);
        return false;
    }
    c->hist[c->hist_pos++ & 63] = yield;
    ++entry->calls;
    if (yield == queue.die) {
        if (request) native::hit(end_yield);
        native::hit(direct_end);
        return unlink_current_process(c);
    }
    if (request) {
        native::hit(request->kind == TaskExit::sleep ? native_sleep_request : loop_yield);
        c->r[A7] = request->wake;
    } else if (yield == queue.sleep) {
        c->r[A7] = pop_word(c);
    }
    store_sleep(c);
    native::hit(direct_sleep);
    return true;
}

// True when the scheduler can advance to the next slot immediately.
bool resume_task(gsp_t *c, uint32_t wake)
{
    set_program_counter(c, wake);  // Legacy task bodies, interrupts and snapshots can observe this address.
    if (!can_resume_task(c)) {
        native::hit(deferred_wake);
        return false;
    }
    const auto owner = c->r[A13];
    do {
        const auto address = program_counter(c);
        auto *entry = find_native_entry(address);
        if (!entry) {
            native::hit(deferred_wake);
            return false;
        }
        native::hit(direct_wake);
        c->hist[c->hist_pos++ & 63] = address;
        c->running_slice = GSP_DIRECT_TASK;
        const bool handled = entry->fn(c) != 0;
        c->running_slice = GSP_FRAME_SLICE;
        if (!handled) {
            auto &requested = machine::machine_of(c)->process_frame.yielded;
            if (requested) {
                restore_legacy_walk_operands(c, requested->walk);
                materialize_task_yield(c, *requested);
                requested.reset();
            }
            ++entry->declined;
            fault(c, address, "direct C++ process wake declined");
            return false;
        }
        ++entry->calls;
        if (finish_task_yield(c)) return true;
        // JSRP, RETP and tail transfers in the same task can run before the next wake.
        if (c->r[A13] != owner || program_counter(c) == address) return false;
    } while (can_resume_task(c));
    return false;
}

struct { uint32_t flag, players, starts, game_time, bad, played_wake, uptime_wake; } uptime;

int finish_uptime(gsp_t *c)
{
    increment_game_counter(c, eq::audit::AUD_UPTIME, uptime.bad);
    c->r[A14] = 0;
    c->z = 1;
    wr_word(c, uptime.flag, 0);
    return die(c, queue.die);
}

int wait_one_audit_tick(gsp_t *c, uint32_t wake)
{
    return sleep(c, LoopSleep{queue.loop_sleep}, 1, wake);
}

int count_played_time(gsp_t *c)
{
    increment_game_counter(c, eq::audit::AUD_PLTIME, uptime.bad);
    return wait_one_audit_tick(c, uptime.uptime_wake);
}

int update_uptime(gsp_t *c)
{
    wr_word(c, uptime.flag, 1);
    const auto players = rd_word(c, uptime.players);
    if (static_cast<int32_t>(rd_word(c, timer.state)) < 0 || !players) return finish_uptime(c);

    increment_game_counter(c, players == 3 ? eq::audit::AUD_2PLAYTIME : eq::audit::AUD_1PLAYTIME, uptime.bad);
    if (players == 3) {
        wr_word(c, uptime.starts, 0);
        wr_word(c, uptime.game_time, 0);
    } else if (rd_word(c, uptime.starts)) {
        wr_word(c, uptime.game_time, rd_word(c, uptime.game_time) + 1);
    }
    return wait_one_audit_tick(c, uptime.played_wake);
}

int begin_main_loop(gsp_t *c)
{
    native::hit(main_tick);
    auto &frame = machine::machine_of(c)->process_frame;
    const auto sp = stack_pointer(c);
    if (frame.phase != ProcessFrame::disabled && sp >= machine::kRamBase + 32 &&
        sp <= machine::kRamEnd && !(sp & 31)) {
        frame.phase = ProcessFrame::dispatching;
        set_stack_pointer(c, stack_pointer(c) - 32);
        frame.return_slot = stack_pointer(c);
    } else {
        if (frame.owns_queue()) frame.phase = ProcessFrame::external;
        push_word(c, main_loop.after_dispatch);
    }
    return begin_process_tick(c);
}

int finish_main_tick(gsp_t *c)
{
    auto &r = c->r;
    if (r[A13]) {
        native::hit(main_error);
        if (!report_error(c, lists.error, 10)) return 1;
    }
    auto random = rd_long(c, main_loop.random);
    random = gsp_rl(c, random, random & 31);
    r[A14] = native::in_word(c, native::kInHcount, eq::gsp::HCOUNT);
    random = gsp_rl(c, random, r[A14] & 31);
    r[A1] = gsp_add(c, random, stack_pointer(c), 0);
    wr_long(c, main_loop.random, r[A1]);
    if (!call_cpp<drain_switch_events>(c) || !call_cpp<advance_sound_tick>(c)) return 1;
    r[A0] = gsp_add(c, rd_long(c, main_loop.count), 1, 0);
    wr_long(c, main_loop.count, r[A0]);
    return begin_main_loop(c);
}
} // namespace

uint32_t read_process_id(gsp_t *c, uint32_t slot)
{
    if (const auto *task = stored_process(c, slot); task && c->fs[0] == 16)
        return c->fe[0] ? gsp_sext(task->id, 16) : task->id;
    return rd_word(c, slot + P::PROCID);
}

void set_process_id(gsp_t *c, uint32_t slot, uint32_t id)
{
    if (auto *task = stored_process(c, slot)) task->id = static_cast<uint16_t>(id);
    else wr_word(c, slot + P::PROCID, id);
}

uint32_t process_ticks(gsp_t *c, uint32_t slot)
{
    if (const auto *task = stored_process(c, slot); task && c->fs[0] == 16)
        return c->fe[0] ? gsp_sext(task->ticks, 16) : task->ticks;
    return rd_word(c, slot + P::PTIME);
}

void set_process_ticks(gsp_t *c, uint32_t slot, uint32_t ticks, unsigned width)
{
    if (auto *task = stored_process(c, slot); task && width == 16) task->ticks = static_cast<uint16_t>(ticks);
    else write_raw(c, slot + P::PTIME, width, ticks);
}

uint32_t process_wake_address(gsp_t *c, uint32_t slot, unsigned width)
{
    if (const auto *task = stored_process(c, slot); task && width == 32) return task->context.wake;
    const auto address = read_raw(c, slot + P::PWAKE, width);
    return c->fe[1] ? gsp_sext(address, width) : address;
}

void set_process_wake_address(gsp_t *c, uint32_t slot, uint32_t address)
{
    if (auto *task = stored_process(c, slot)) {
        if (task->context.wake != address) task->clear_continuations();
        task->context.wake = address;
    } else wr_long(c, slot + P::PWAKE, address);
}

uint32_t next_process_slot(gsp_t *c, uint32_t previous) { return load_link(c, previous); }

bool dispatch_next(gsp_t *c)
{
    auto &slot = c->r[A13];
    while ((slot = load_link(c, slot)) != 0) {
        auto *task = stored_process(c, slot);
        const auto time = task && c->fs[0] == 16 ? (c->fe[0] ? gsp_sext(task->ticks, 16) : task->ticks)
                                                  : rd_word(c, slot + P::PTIME);
        c->r[A0] = gsp_sub(c, time, 1, 0);
        if (task) task->ticks = static_cast<uint16_t>(c->r[A0]);
        else wr_word(c, slot + P::PTIME, c->r[A0]);
        if (static_cast<int32_t>(c->r[A0]) > 0) { native::hit(waiting); continue; }
        native::hit(awake);
        c->r[A1] = gsp_add(c, slot, P::PSPTR, 0);
        if (task) {
            auto &r = c->r;
            const auto &ctx = task->context;
            r[A12] = ctx.stack;
            r[A11] = ctx.a11;
            r[A10] = ctx.a10;
            r[A9] = ctx.a9;
            r[A8] = ctx.a8;
            r[A7] = ctx.wake;
            r[A1] += 6 * 32;
        } else {
            for (int reg = A12; reg >= A7; --reg) {
                c->r[reg] = rd_long(c, c->r[A1]);
                c->r[A1] += 32;
            }
        }
        if (!resume_task(c, c->r[A7])) return false;
    }
    native::hit(end_of_list);
    GSP_NZ(c, slot);
    c->v = 0;
    auto &frame = machine::machine_of(c)->process_frame;
    if (frame.owns_queue() && stack_pointer(c) == frame.return_slot) {
        frame.phase = ProcessFrame::external;
        set_stack_pointer(c, stack_pointer(c) + 32);
        native::hit(frame_end);
        finish_main_tick(c);
        return false;
    }
    returns(c);
    if (program_counter(c) == main_loop.after_dispatch) {
        finish_main_tick(c);
        return false;
    }
    return true;
}

namespace {
int resume_process_tick(gsp_t *c)
{
    auto &frame = machine::machine_of(c)->process_frame;
    if (frame.phase == ProcessFrame::waiting) frame.phase = ProcessFrame::dispatching;
    c->r[A0] = read_frame_word(c, FrameWord::elapsed);
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    if (!c->r[A0]) {
        native::hit(display_wait);
        if (frame.phase == ProcessFrame::dispatching && stack_pointer(c) == frame.return_slot)
            frame.phase = ProcessFrame::waiting;
        set_program_counter(c, queue.wait);
    c->budget = 0;
        return 1;
    }
    if (call_cpp<update_play_timer>(c)) dispatch_next(c);
    return 1;
}
} // namespace

bool owns_process_frame(gsp_t *c)
{
    const auto &frame = machine::machine_of(c)->process_frame;
    return frame.owns_queue() && stack_pointer(c) == frame.return_slot;
}

bool publish_task_yield(gsp_t *c, TaskExit kind, uint32_t legacy_target, uint32_t wake)
{
    if (!owns_process_frame(c) || legacy_target != lifecycle_entry(kind)) return false;
    machine::machine_of(c)->process_frame.yielded = TaskYield{kind, wake, {}};
    return true;
}

void start_frame_queue(gsp_t *c)
{
    c->hist[c->hist_pos++ & 63] = program_counter(c);
    begin_main_loop(c);
}

void continue_after_task_yield(gsp_t *c)
{
    if (finish_task_yield(c) ||
        (machine::machine_of(c)->process_frame.phase == ProcessFrame::dispatching && can_resume_task(c) &&
         resume_task(c, program_counter(c))))
        dispatch_next(c);
}

void resume_frame_queue(gsp_t *c)
{
    native::hit(frame_resume);
    c->hist[c->hist_pos++ & 63] = queue.wait;
    resume_process_tick(c);
}

int begin_process_tick(gsp_t *c)
{
    native::hit(dispatch);
    auto &r = c->r;
    r[A13] = lists.active;
    write_frame_word(c, FrameWord::elapsed, 0);

    bool changed;
    do {
        changed = false;
        auto current = queue.objects;
        auto previous = current;
        auto z = gsp_sll(c, 1, 31);
        auto y = r[A5];
        while (const auto next = next_object_slot(c, current)) {
            const auto next_z = object_depth(c, next);
            const auto next_y = object_y(c, next);
            const bool depth_equal = gsp_sub(c, next_z, z, 0) == 0;
            if (depth_equal) gsp_sub(c, next_y, y, 0);
            const bool shallower = depth_equal ? static_cast<int32_t>(next_y) < static_cast<int32_t>(y)
                                               : static_cast<int32_t>(next_z) < static_cast<int32_t>(z);
            if (shallower) {
                native::hit(swapped);
                set_object_link(c, previous, next);
                set_object_link(c, current, next_object_slot(c, next));
                set_object_link(c, next, current);
                previous = next;
                changed = true;
                c->st_rest |= GSP_ST_IE; // MPROC re-enables interrupts after each three-link swap.
            } else {
                previous = current;
                current = next;
                z = next_z;
                y = next_y;
            }
            r[A4] = previous;
            r[A5] = y;
            r[A6] = next_z;
            r[A7] = next_y;
        }
        r[A1] = z;
        if (changed) native::hit(another_pass);
    } while (changed);
    r[A2] = r[A8] = 0;
    return resume_process_tick(c);
}

bool update_play_timer(gsp_t *c)
{
    native::hit(timer_tick);
    auto &r = c->r;
    if (rd_word(c, timer.state) == eq::game::INAMODE) {
        native::hit(attract_tick);
        const auto buttons = ~native::in_word(c, native::kInSwitch, rd_long(c, timer.switches)) & 0x7f7fu;
        auto window = static_cast<int32_t>(rd_word(c, timer.octopus_window));
        if (window <= 0 && buttons == 0x7171u) window = eq::display::TSEC;
        if (window > 0) {
            wr_word(c, timer.octopus_window, --window);
            if (!window && buttons == 0x0202u) {
                native::hit(octopus_page);
                r[A13] = lists.active;
                if (!create(c, eq::game::AMODE_PID, timer.octopus)) return false;
            }
        }
    }
    r[A1] = read_frame_word(c, FrameWord::elapsed);
    r[A0] = gsp_sub(c, rd_word(c, timer.countdown), r[A1], 0);
    wr_word(c, timer.countdown, r[A0]);
    if (static_cast<int32_t>(r[A0]) <= 0) {
        native::hit(audit_update);
        if (!create(c, eq::game::AUDIT_UD_PID, timer.audit)) return false;
        r[A0] = 5 * eq::display::TSEC;
        GSP_NZ(c, r[A0]);
        c->v = 0;
    }
    wr_word(c, timer.countdown, r[A0]);
    return true;
}

bool remove_process(gsp_t *c)
{
    native::hit(kill_one);
    auto &r = c->r;
    const auto target = r[A0];
    if (!gsp_sub(c, r[A13], target, 0)) return true;
    r[A14] = lists.active;
    while ((r[A1] = load_link(c, r[A14])) != 0) {
        if (!gsp_sub(c, target, r[A1], 0)) {
            release_slot(c, r[A14], target, r[A0], true);
            return true;
        }
        r[A14] = r[A1];
    }
    native::hit(kill_absent);
    return report_error(c, lists.error, 6);
}

bool remove_process_class(gsp_t *c) { c->r[A1] = 0; return remove_class(c, false); }
bool remove_including_protected(gsp_t *c) { c->r[A1] = 0; return remove_class(c, true); }
bool remove_masked_processes(gsp_t *c) { c->r[A1] = ~c->r[A1]; return remove_class(c, false); }

// EXISTP walks the active list in order and excludes the process making the query.
uint32_t find_other_process(gsp_t *c, uint32_t id, uint32_t mask)
{
    c->r[A1] = mask;
    const auto wanted = gsp_sext(id, c->fs[0]) & mask;
    auto slot = lists.active;
    while ((slot = c->fs[1] == 32 ? load_link(c, slot) : load_field(c, slot, 1)) != 0) {
        const auto candidate = read_process_id(c, slot) & mask;
        gsp_sub(c, candidate, wanted, 0);
        if (candidate != wanted) continue;
        gsp_sub(c, c->r[A13], slot, 0);
        if (c->r[A13] != slot) break;
    }
    native::hit(slot ? found_process : missing_process);
    c->r[A0] = slot;
    GSP_NZ(c, slot);
    c->v = 0;
    return slot;
}

bool insert_process_before(gsp_t *c) { return allocate_process(c, Allocation::before); }

bool create_special_process(gsp_t *c) { return allocate_process(c, Allocation::special); }

bool create_process(gsp_t *c) { return allocate_process(c, Allocation::after); }

bool can_create_process(gsp_t *c, uint32_t start)
{
    return start >= eq::sys::ROM && load_link(c, lists.free);
}

namespace {
bool create_after(gsp_t *c, uint32_t id, uint32_t start, unsigned saved_slots,
                  std::optional<uint32_t> exhausted_caller)
{
    c->r[A1] = id;
    c->r[A7] = start;
    if (can_create_process(c, start)) return create_process(c);
    set_stack_pointer(c, stack_pointer(c) - 32 * saved_slots);
    const bool ok = call_cpp<allocate_process>(c, {}, 1, Allocation::after, exhausted_caller);
    set_stack_pointer(c, stack_pointer(c) + 32 * saved_slots);
    return ok;
}
}

bool create(gsp_t *c, uint32_t id, uint32_t start)
{
    return create_after(c, id, start, 0, std::nullopt);
}

bool create(gsp_t *c, uint32_t id, uint32_t start, uint32_t argument)
{
    // The child inherits the caller's A10 process local as its argument.
    c->r[A10] = argument;
    return create(c, id, start);
}

ProcessLocals current_process_locals(const gsp_t *c)
{
    return {c->r[A8], c->r[A9], c->r[A10], c->r[A11]};
}

ProcessLocals load_process_locals(gsp_t *c, uint32_t slot)
{
    if (const auto *task = stored_process(c, slot)) {
        const auto &ctx = task->context;
        return {ctx.a8, ctx.a9, ctx.a10, ctx.a11};
    }
    return {rd_long(c, slot + P::PA8), rd_long(c, slot + P::PA9),
            rd_long(c, slot + P::PA10), rd_long(c, slot + P::PA11)};
}

void publish_process_locals(gsp_t *c, const ProcessLocals &locals)
{
    c->r[A8] = locals.a8;
    c->r[A9] = locals.a9;
    c->r[A10] = locals.a10;
    c->r[A11] = locals.a11;
}

ProcessWake resume_process_locals(gsp_t *c)
{
    const bool scheduled = c->running_slice == GSP_DIRECT_TASK && owns_process_frame(c);
    return {scheduled ? load_process_locals(c, c->r[A13]) : current_process_locals(c), scheduled};
}

ProcessTask read_process_task(gsp_t *c)
{
    return {Process(c).base, resume_process_locals(c).locals};
}

int sleep_task(gsp_t *c, uint32_t sleeper, uint32_t ticks, uint32_t wake, const ProcessLocals &locals)
{
    publish_process_locals(c, locals);
    return sleep(c, sleeper, ticks, wake);
}

void restore_legacy_walk_operands(gsp_t *c, const WalkCarryover &walk)
{
    if (walk.movement) c->r[A3] = *walk.movement;
    if (walk.facing) c->r[A4] = *walk.facing;
}

int finish_task_walk_carryover(gsp_t *c, int result, const WalkCarryover &walk)
{
    auto &yielded = machine::machine_of(c)->process_frame.yielded;
    if (c->running_slice == GSP_DIRECT_TASK && yielded) {
        if (walk.movement) yielded->walk.movement = walk.movement;
        if (walk.facing) yielded->walk.facing = walk.facing;
    } else {
        restore_legacy_walk_operands(c, walk);
    }
    return result;
}

namespace {
native::Probe presentation_restored("presentation: restored task from snapshot");
native::Probe nested_screen_restored("nested screen: restored return from snapshot");
native::Probe button_wait_restored("button wait: restored return from snapshot");
std::array<uint32_t, 5> nested_returns;
std::array<uint32_t, static_cast<unsigned>(ButtonWaitExit::count)> button_wait_returns;
std::array<uint32_t, static_cast<unsigned>(AttractExit::count)> attract_addresses;

bool presentation_fits(uint32_t owner, uint32_t stack, unsigned words)
{
    const auto stride = owner >= lists.special_start ? P::SPRCSIZ : P::PRCSIZ;
    return !(stack & 31) && stack >= owner + P::PDATA && stack <= owner + stride - words * 32;
}
}

void bind_nested_screen_returns(const Symbols &s)
{
    nested_returns = {s("STORIES::#mug_done.after_print_story"),
                      s("SPECIAL::CREATE_TEXT_LINE.after_generic_display"),
                      s("SELECT::do_game_over.after_generic_display"),
                      s("ATTRACT::octopus_page.after_generic_display"),
                      s("ATTRACT::#no_bleedin_announcer.after_show_hstd")};
}

uint32_t legacy_nested_screen_return(NestedScreenExit exit)
{
    return nested_returns[static_cast<unsigned>(exit)];
}

bool begin_nested_screen(gsp_t *c, NestedScreenExit exit)
{
    const auto parent = legacy_nested_screen_return(exit);
    if (translated_modules()) {
        push_process_return(c, parent);
        return true;
    }
    const auto stack = c->r[A12] - 32;
    if (!reserve_presentation(c, Process(c).base, NestedScreenContinuation{exit, stack}, 1)) return false;
    set_result_flags(c, c->r[A7] = parent);
    c->c = 0;
    return true;
}

std::optional<NestedScreenExit> end_nested_screen(gsp_t *c, std::initializer_list<NestedScreenExit> allowed)
{
    const auto owner = Process(c).base;
    auto *slot = presentation_task(c, owner);
    if (!slot) return std::nullopt;
    const auto stack = c->r[A12];
    const bool imported = !slot->presentation;
    const auto *state = resume_presentation<NestedScreenContinuation>(c, owner, *slot, 1,
        [allowed, stack](const PresentationWords &words) -> std::optional<NestedScreenContinuation> {
            for (const auto exit : allowed)
                if (words[0] && words[0] == legacy_nested_screen_return(exit)) return NestedScreenContinuation{exit, stack};
            return std::nullopt;
        });
    if (!state || state->stack != stack) return std::nullopt;
    for (const auto exit : allowed) {
        if (state->exit != exit) continue;
        finish_presentation(c, *slot, 1);
        if (imported) native::hit(nested_screen_restored);
        return exit;
    }
    return std::nullopt;
}

ProcessSlot *presentation_task(gsp_t *c, uint32_t owner) { return stored_process(c, owner); }

void bind_attract_return(AttractExit exit, uint32_t address)
{
    attract_addresses[static_cast<unsigned>(exit)] = address;
}

uint32_t legacy_attract_return(AttractExit exit)
{
    return attract_addresses[static_cast<unsigned>(exit)];
}

bool begin_attract_return(gsp_t *c, AttractExit exit)
{
    const auto parent = legacy_attract_return(exit);
    if (translated_modules() || c->trace || c->block_profile) {
        push_process_return(c, parent);
        return true;
    }
    const auto owner = Process(c).base;
    auto *slot = stored_process(c, owner);
    const auto stack = c->r[A12] - 32;
    if (!parent || !slot || slot->attract_count == slot->attract_depth || !presentation_fits(owner, stack, 1))
        return false;
    c->r[A7] = gsp_add(c, parent - 0x60, 0x60, 0);
    c->r[A12] = stack;
    slot->attract_returns[slot->attract_count++] = {exit, stack};
    if (owner < lists.special_start && stack - owner == GSP_PROCESS_TAUNT_WORD_BITS)
        slot->round_taunt_word.set(parent);
    return true;
}

AttractReturn take_attract_return(gsp_t *c)
{
    const auto owner = Process(c).base;
    auto *slot = stored_process(c, owner);
    const auto stack = c->r[A12];
    if (slot && slot->attract_count) {
        const auto saved = slot->attract_returns[slot->attract_count - 1];
        if (saved.stack == stack) {
            --slot->attract_count;
            c->r[A12] += 32;
            return {saved.exit, 0};
        }
        if (stack > saved.stack) return {};
    }
    if (!presentation_fits(owner, stack, 1) && c->running_slice == GSP_DIRECT_TASK) return {};
    const auto parent = restore_process_word(c);
    const auto known = std::find(attract_addresses.begin(), attract_addresses.end(), parent);
    if (!parent || known == attract_addresses.end()) return {std::nullopt, parent};
    return {static_cast<AttractExit>(known - attract_addresses.begin()), parent};
}

void bind_button_wait_return(ButtonWaitExit exit, uint32_t address)
{
    button_wait_returns[static_cast<unsigned>(exit)] = address;
}

uint32_t legacy_button_wait_return(ButtonWaitExit exit)
{
    return button_wait_returns[static_cast<unsigned>(exit)];
}

bool begin_button_wait(gsp_t *c, ButtonWaitExit exit)
{
    const auto owner = Process(c).base;
    auto *slot = stored_process(c, owner);
    const auto stack = c->r[A12] - 32;
    if (!slot || slot->button_wait || !presentation_fits(owner, stack, 1)) return false;
    const auto parent = legacy_button_wait_return(exit);
    if (!parent) return false;
    c->r[A7] = gsp_add(c, parent - 0x60, 0x60, 0);
    c->r[A12] = stack;
    slot->button_wait = ButtonWaitContinuation{exit, stack};
    if (owner < lists.special_start && stack - owner == GSP_PROCESS_TAUNT_WORD_BITS)
        slot->round_taunt_word.set(parent);
    return true;
}

std::optional<ButtonWaitExit> end_button_wait(gsp_t *c)
{
    const auto owner = Process(c).base;
    auto *slot = stored_process(c, owner);
    const auto stack = c->r[A12];
    if (!slot || !presentation_fits(owner, stack, 1)) return std::nullopt;
    if (slot->button_wait) {
        if (slot->button_wait->stack != stack) return std::nullopt;
        const auto exit = slot->button_wait->exit;
        slot->button_wait.reset();
        c->r[A12] += 32;
        return exit;
    }

    const auto words = read_presentation_words(c, owner, 1);
    if (!words || !(*words)[0]) return std::nullopt;
    const auto found = std::find(button_wait_returns.begin(), button_wait_returns.end(), (*words)[0]);
    if (found == button_wait_returns.end()) return std::nullopt;
    c->r[A12] += 32;
    native::hit(button_wait_restored);
    return static_cast<ButtonWaitExit>(found - button_wait_returns.begin());
}

bool reserve_match_flow(gsp_t *c, uint32_t owner, MatchFlowExit exit)
{
    auto *task = stored_process(c, owner);
    const auto stack = c->r[A12] - 32;
    if (!task || task->match_flow || !presentation_fits(owner, stack, 1)) {
        invalid_presentation(c);
        return false;
    }
    c->r[A12] = stack;
    task->match_flow = MatchFlowContinuation{exit, stack};
    if (owner < lists.special_start && stack - owner == GSP_PROCESS_TAUNT_WORD_BITS)
        task->round_taunt_word.set(legacy_match_flow_return(exit));
    return true;
}

bool reserve_presentation(gsp_t *c, uint32_t owner, PresentationContinuation pending, unsigned words)
{
    auto *task = stored_process(c, owner);
    const auto stack = c->r[A12] - words * 32;
    if (!task || task->presentation || !presentation_fits(owner, stack, words)) {
        invalid_presentation(c);
        return false;
    }
    // Keep the board's stack depth. The compatibility words are written when saving FWM3.
    c->r[A12] = stack;
    revise_presentation(c, owner, *task, pending);
    return true;
}

void revise_presentation(gsp_t *c, uint32_t owner, ProcessSlot &slot, PresentationContinuation pending)
{
    project_presentation_taunt_word(c, owner, c->r[A12], pending);
    slot.presentation = pending;
}

std::optional<PresentationWords> read_presentation_words(gsp_t *c, uint32_t owner, unsigned words)
{
    const auto stack = c->r[A12];
    if (!stored_process(c, owner) || words > PresentationWords{}.size() ||
        !presentation_fits(owner, stack, words)) return std::nullopt;
    PresentationWords saved{};
    for (unsigned i = 0; i < words; ++i) saved[i] = rd_long(c, stack + i * 32);
    return saved;
}

void restore_presentation(ProcessSlot &slot, PresentationContinuation pending)
{
    slot.presentation = pending;
    native::hit(presentation_restored);
}

void finish_presentation(gsp_t *c, ProcessSlot &slot, unsigned words)
{
    slot.presentation.reset();
    c->r[A12] += words * 32;
}

int invalid_presentation(gsp_t *c)
{
    fault(c, program_counter(c), "invalid presentation task continuation");
    return 1;
}

// These words retain the original process stack layout in cross-build snapshots.
void save_process_word(gsp_t *c, uint32_t value)
{
    c->r[A12] -= 32;
    wr_long(c, c->r[A12], value);
}

uint32_t restore_process_word(gsp_t *c)
{
    const auto value = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    return value;
}

int resume_original_process(gsp_t *c, uint32_t parent, uint32_t following)
{
    c->r[A7] = following;
    set_program_counter(c, parent);
    return 1;
}

ActorFrame::ActorFrame(gsp_t *c, uint32_t actor, unsigned depth)
    : cpu(c), owner(Process(c).base), slots(depth)
{
    cpu->r[A13] = actor;
    set_stack_pointer(cpu, stack_pointer(cpu) - slots * 32);
}

ActorFrame::~ActorFrame()
{
    set_stack_pointer(cpu, stack_pointer(cpu) + slots * 32);
    cpu->r[A13] = owner;
}

bool can_spawn_processes(gsp_t *c, uint32_t wake, unsigned count)
{
    if (wake < eq::sys::ROM || c->fs[0] != 16 || c->fs[1] != 32) return false;
    auto link = lists.free;
    for (unsigned i = 0; i < count; ++i) {
        link = load_link(c, link);
        if (!link) return false;
    }
    return true;
}

std::optional<uint32_t> spawn_process(gsp_t *c, uint32_t parent, uint32_t id, uint32_t wake, const ProcessLocals &locals)
{
    if (!can_spawn_processes(c, wake, 1)) return std::nullopt;
    native::hit(created);
    const auto slot = load_link(c, lists.free);
    store_link(c, lists.free, load_link(c, slot));
    link_child(c, parent, slot);
    const bool special_slot = slot >= lists.special_start;
    if (special_slot) native::hit(large_stack);
    const auto stack = slot + (special_slot ? P::SPRCSIZ : P::PRCSIZ);
    store_child_context(c, slot, id, {wake, locals.a8, locals.a9, locals.a10, locals.a11}, stack, 16);
    return slot;
}

void project_process_creation(gsp_t *c, uint32_t slot, uint32_t id, uint32_t wake)
{
    auto &r = c->r;
    r[A0] = slot;
    r[A1] = id;
    r[A7] = wake;
    r[A14] = slot + P::PROCID;
    r[B0] = r[A12];
    // The old allocator adds the negative stack size difference for regular slots.
    c->c = slot < lists.special_start;
    set_result_flags(c, r[A12]);
}

std::optional<uint32_t> create_child_with_diagnostics(gsp_t *c, uint32_t parent, uint32_t id, uint32_t wake,
                                                      const ProcessLocals &locals, unsigned saved_slots,
                                                      std::optional<uint32_t> exhausted_caller)
{
    // Use the original allocator at the historical frame depth when it can report an error.
    auto &r = c->r;
    const auto owner = r[A13];
    const auto caller_locals = current_process_locals(c);
    r[A13] = parent;
    publish_process_locals(c, locals);
    const bool ok = create_after(c, id, wake, saved_slots, exhausted_caller);
    r[A13] = owner;
    publish_process_locals(c, caller_locals);
    if (!ok) return std::nullopt;
    return r[A0]; // The release error handler can return with no slot (zero).
}

bool try_restart_process(gsp_t *c, uint32_t slot, uint32_t id, uint32_t wake, const ProcessLocals &locals)
{
    if (!slot || wake < eq::sys::ROM || c->fs[0] != 16 || c->fs[1] != 32) return false;
    native::hit(transfer);
    const bool special_slot = slot >= lists.special_start;
    if (special_slot) native::hit(large_stack);
    const auto stack = slot + (special_slot ? P::SPRCSIZ : P::PRCSIZ);
    store_child_context(c, slot, id, {wake, locals.a8, locals.a9, locals.a10, locals.a11}, stack, 16);
    return true;
}

namespace {
void recycle_process_slot(gsp_t *c, uint32_t link, uint32_t slot)
{
    if (auto *task = stored_process(c, slot)) task->clear_continuations();
    store_link(c, link, load_link(c, slot));
    const auto free_list = slot >= lists.special_start ? lists.special_free : lists.free;
    store_link(c, slot, load_link(c, free_list));
    store_link(c, free_list, slot);
}
}

bool remove_process_slot(gsp_t *c, uint32_t parent, uint32_t target, uint32_t caller)
{
    native::hit(kill_one);
    if (parent == target) return true;
    auto link = lists.active;
    while (const auto slot = load_link(c, link)) {
        if (slot == target) {
            recycle_process_slot(c, link, slot);
            return true;
        }
        link = slot;
    }
    native::hit(kill_absent);
    push_word(c, caller);
    if (!report_error(c, lists.error, 6)) return false;
    pop_word(c);
    return true;
}

void remove_processes_by_id(gsp_t *c, uint32_t parent, uint32_t id, ProtectedProcesses protected_processes)
{
    native::hit(kill_class);
    if (protected_processes == ProtectedProcesses::include) id = gsp_sext(id, c->fs[0]);
    auto link = lists.active;
    while (const auto slot = load_link(c, link)) {
        const auto candidate = read_process_id(c, slot);
        if (protected_processes == ProtectedProcesses::keep && static_cast<int32_t>(candidate) < 0) {
            native::hit(protected_pid);
        } else if (candidate == id) {
            if (slot != parent) {
                recycle_process_slot(c, link, slot);
                continue;
            }
            native::hit(keep_self);
        }
        link = slot;
    }
}

namespace {
int create_process_entry(gsp_t *c) { return create_process(c) ? returns(c) : 1; }
}

bool create_animation_child(gsp_t *c, const AnimationChild &child, unsigned callback_slots)
{
    auto &r = c->r;
    r[A1] = child.id;
    r[A7] = child.wake;
    r[A8] = child.arguments;
    r[A11] = child.owner;
    const auto slot = load_link(c, lists.free);
    if (!slot || child.wake < eq::sys::ROM) {
        // GETPRC diagnostics can inspect the caller. Recreate the command's saved
        // track and call depth only here, retaining the allocator's error semantics.
        const auto skipped = (callback_slots + 1) * 32;
        r[A10] = child.track;
        r[A13] = child.parent;
        set_stack_pointer(c, stack_pointer(c) - callback_slots * 32);
        push_word(c, child.track);
        const bool ok = call_cpp<create_process>(c);
        set_stack_pointer(c, stack_pointer(c) + skipped);
        return ok;
    }

    native::hit(created);
    native::hit(animation_child);
    r[B0] = r[A12];
    store_link(c, lists.free, load_link(c, slot));
    link_child(c, child.parent, slot);
    write_child_context(c, slot, child.id, {child.wake, child.arguments, r[A9], child.track, child.owner});
    r[A0] = slot;
    return restore_creator_stack(c);
}

bool transfer_process(gsp_t *c)
{
    native::hit(transfer);
    c->r[B0] = c->r[A12];
    return initialize_process(c) && restore_creator_stack(c);
}

void initialize_process_lists(gsp_t *c)
{
    for (auto &slot : machine::machine_of(c)->processes.slots) slot.clear_continuations();
    const auto link_pool = [c](uint32_t head, uint32_t slot, unsigned count, uint32_t stride) {
        store_link(c, head, slot);
        for (unsigned i = 1; i < count; ++i) {
            store_link(c, slot, slot + stride);
            slot += stride;
        }
        store_link(c, slot, 0);
        return slot;
    };

    c->r[A13] = lists.active;  // The first tasks are inserted after this list head.
    store_link(c, lists.active, 0);
    link_pool(lists.free, lists.normal_start, P::NPROC, P::PRCSIZ);
    c->r[A14] = link_pool(lists.special_free, lists.special_start, P::SNPROC, P::SPRCSIZ);
    c->r[A1] = gsp_add(c, c->r[A14], P::SPRCSIZ, 0);
    c->r[A0] = c->r[B0] = 0;
}

void bind_process_lists(const Symbols &s)
{
    lists = {s("ACTIVE"), s("FREE"), s("SFREE"), s("PRCSTR"), s("SPRCSTR"), s("ERRORLOG")};
}

bool register_process_lifecycle(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_lists(s);
    bind_switch_events(s);
    bind_sound_tick(s);
    main_loop = {s("WRESTLE::mainlp.after_process_dispatch"), s("RAND"), s("PCNT")};
    queue = {s("OBJLST"), s("__blk2#lp2"), s("PRCSLP"), s("PRCLSP"), s("SUCIDE")};
    timer = {s("GAMSTATE"), s("_switch_addr"), s("OCT_FLG"), s("playtimer"), s("octopus_page"), s("audit_ud")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("process_dispatch"), begin_process_tick},
        {s("L_TIMER"), [](gsp_t *c) { return update_play_timer(c) ? returns(c) : 1; }},
        {s("EXISTP"), [](gsp_t *c) { find_other_process(c, c->r[A0], c->r[A1]); return returns(c); }},
        {s("GETPRC"), create_process_entry},
        {s("GETPRC_INSERT"), [](gsp_t *c) { return insert_process_before(c) ? returns(c) : 1; }},
        {s("GETSPRC"), [](gsp_t *c) { return create_special_process(c) ? returns(c) : 1; }},
        {s("XFERPROC"), [](gsp_t *c) { return transfer_process(c) ? returns(c) : 1; }},
        {s("prcd1"), [](gsp_t *c) { dispatch_next(c); return 1; }},
        {s("KILL"), [](gsp_t *c) { return remove_process(c) ? returns(c) : 1; }},
        {s("KIL1C"), [](gsp_t *c) { remove_process_class(c); return returns(c); }},
        {s("KILALL"), [](gsp_t *c) { remove_masked_processes(c); return returns(c); }},
        {s("KILALLN"), [](gsp_t *c) { remove_class(c, false); return returns(c); }},
        {s("IKIL1C"), [](gsp_t *c) { remove_including_protected(c); return returns(c); }},
        {s("IKILALLN"), [](gsp_t *c) { remove_class(c, true); return returns(c); }}
    };
    uptime = {s("audit_ud_flag"), s("PSTATUS"), s("PSTARTS"), s("THIS_GAME_TIME"), s("BAD_AUD"),
              s("AUDIT::NO_NEED_TO_DO_ANYTHING.wake1"), s("#skip")};
    const std::pair<uint32_t, gsp_native_fn> direct[] = {
        {timer.audit, update_uptime}, {uptime.played_wake, count_played_time}, {uptime.uptime_wake, finish_uptime},
        {s("mainlp"), begin_main_loop}, {queue.wait, resume_process_tick},
        {queue.sleep, sleep_after_call},
        {queue.loop_sleep, save_sleep}, {queue.die, end_process}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : direct)
        if (!register_native_entry(address, fn, "process lifecycle")) { error = "cannot register scheduler entries"; return false; }
    for (const auto &[address, fn] : entries)
        if (!register_native_entry(address, fn, "process lifecycle")) { error = "cannot register process lifecycle"; return false; }
    return true;
}
} // namespace wwf::game
