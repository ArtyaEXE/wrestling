#include "game/palette_tasks.h"
#include "game/palette_data.h"
#include "game/match_setup.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, die, fade_wake, buffer_find, buffer_step, table_find, table_step;
} tasks;

template<PaletteFade Range> int start_fade(gsp_t *c)
{
    const auto task = read_process_task(c);
    const auto locals = begin_palette_fade(c, Range, task.locals);
    return sleep_task(c, tasks.sleep, 1, tasks.fade_wake, locals);
}

int resume_fade(gsp_t *c)
{
    const auto task = read_process_task(c);
    const auto next = advance_palette_fade(c, task.locals);
    return next ? sleep_task(c, tasks.sleep, 1, tasks.fade_wake, *next) : die(c, tasks.die);
}

int wait_for_buffer(gsp_t *c)
{
    return sleep_task(c, tasks.sleep, 4, tasks.buffer_find, read_process_task(c).locals);
}

int rotate_buffer(gsp_t *c, ProcessTask &task)
{
    queue_buffer_cycle(c, task);
    return sleep_task(c, tasks.sleep, task.locals.a11, tasks.buffer_step, task.locals);
}

int find_buffer(gsp_t *c)
{
    auto task = read_process_task(c);
    return start_buffer_cycle(c, task) ? rotate_buffer(c, task) : wait_for_buffer(c);
}

int resume_buffer(gsp_t *c)
{
    auto task = read_process_task(c);
    return rotate_buffer(c, task);
}

void save_palette_binding(gsp_t *c, PaletteBinding binding)
{
    // Keep the existing process snapshot layout for a running CYCLE_TABLE task.
    c->r[A12] -= 64;
    wr_long(c, c->r[A12], binding.source);
    wr_long(c, c->r[A12] + 32, binding.slot);
}

PaletteBinding load_palette_binding(gsp_t *c)
{
    const auto saved = c->r[A12];
    return {rd_long(c, saved + 32), rd_long(c, saved)};
}

int publish_table_cycle(gsp_t *c, const ProcessTask &task, PaletteBinding binding)
{
    if (!queue_table_cycle(c, task, binding)) return die(c, tasks.die);
    return sleep_task(c, tasks.sleep, task.locals.a11, tasks.table_step, task.locals);
}

int find_table(gsp_t *c)
{
    auto task = read_process_task(c);
    const auto binding = start_table_cycle(c, task);
    if (!binding) return sleep_task(c, tasks.sleep, 60, tasks.table_find, task.locals);
    save_palette_binding(c, *binding);
    return publish_table_cycle(c, task, *binding);
}

int resume_table(gsp_t *c)
{
    auto task = read_process_task(c);
    advance_table_cycle(c, task);
    return publish_table_cycle(c, task, load_palette_binding(c));
}

int finish_skirt_update(gsp_t *c, ProcessLocals locals, std::optional<PaletteTransfer> previous = std::nullopt)
{
    const auto pending = advance_skirt_palettes(c, locals, previous);
    if (!pending) return die(c, skirts.die);

    // An existing snapshot may already have this upload on the process stack.
    const auto saved = c->r[A12] -= 96;
    wr_long(c, saved, pending->colors);
    wr_long(c, saved + 32, pending->destination);
    wr_long(c, saved + 64, pending->source);
    return sleep_task(c, skirts.sleep, 1, skirts.retry, locals);
}

template<bool Reapply> int change_skirts(gsp_t *c)
{
    auto locals = read_process_task(c).locals;
    if (!start_skirt_palettes(c, locals, Reapply)) return die(c, skirts.die);
    return finish_skirt_update(c, locals);
}

int resume_skirt_upload(gsp_t *c)
{
    const auto locals = read_process_task(c).locals;
    const auto saved = c->r[A12];
    const PaletteTransfer pending{rd_long(c, saved + 64), rd_long(c, saved + 32), rd_long(c, saved)};
    c->r[A12] += 96;
    return finish_skirt_update(c, locals, pending);
}
} // namespace

static std::optional<PaletteSlot> load_game_palette_answer(gsp_t *c, uint32_t source, bool *answer)
{
    namespace P = eq::sys;
    const auto allocation = install_foreground_palette(c, source);
    const auto installed = allocation.installed();
    auto &r = c->r;
    const auto extend_color = [c](uint16_t value) { return c->fe[0] ? gsp_sext(value, 16) : uint32_t(value); };

    // A few callers still run in the original ABI. Publish the observable scratch
    // values after allocation has finished using explicit memory and queue data.
    if (allocation.admission) {
        r[B0] = allocation.admission->remaining;
        r[B0 + 1] = P::NUMPAL - allocation.slot->bank;
        r[A14] = extend_color(allocation.admission->occupied_count);
    } else if (allocation.last_reclaim_value) {
        r[A14] = extend_color(*allocation.last_reclaim_value);
    }
    if (installed) {
        r[A0] = installed->color_map();
        const auto cursor = installed->address + (allocation.admission ? 0 : P::PALRSIZ);
        const auto lhs = cursor;
        r[A1] = gsp_add(c, cursor, 1, 0);
        if (answer) *answer = r[A1] < lhs;
    } else {
        r[A0] = 0;
        r[A1] = allocation.slot ? allocation.slot->address + P::PALRSIZ : allocation.pool_end;
        set_result_flags(c, r[A2]);
        c->c = 0;
        c->z = 1;
        if (answer) *answer = false;  // a declined palette resets the carry to zero
    }
    return installed;
}

std::optional<PaletteSlot> load_game_palette(gsp_t *c, uint32_t source, unsigned)
{
    return load_game_palette_answer(c, source, nullptr);
}

bool get_foreground_palette_answer(gsp_t *c, bool &answer)
{
    load_game_palette_answer(c, c->r[A0], &answer);
    return true;
}

bool get_foreground_palette(gsp_t *c)
{
    load_game_palette(c, c->r[A0]);
    return true;
}

void clean_game_palettes(gsp_t *c)
{
    namespace P = eq::sys;
    const auto last = reclaim_unused_palettes(c);
    c->r[A14] = c->fe[0] ? gsp_sext(last, 16) : uint32_t(last);
    gsp_add(c, palette_storage::lists.palettes + (P::NUMPAL - 1) * P::PALRSIZ, P::PALRSIZ, 0);
}

void reset_game_palettes(gsp_t *c)
{
    c->r[B0] = 0;
    load_game_palette(c, reset_palette_storage(c));
}

bool register_palette_queue(const SymbolLookup &sym, std::string &error)
{
    bind_palette_queue({sym, error});
    return error.empty();
}

bool register_palette_lists(const SymbolLookup &sym, std::string &error)
{
    bind_palette_lists({sym, error});
    return error.empty();
}

bool register_palette_allocation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    const auto load = s("pal_getf");
    if (!error.empty()) return false;
    if (register_native_entry(load, [](gsp_t *c) { get_foreground_palette(c); return returns(c); }, "pal_getf"))
        return true;
    error = "cannot register palette allocation for generated moves";
    return false;
}

bool register_skirt_tasks(const Symbols &s)
{
    const auto init = s("INIT_SKIRTS"), change = s("CHANGE_SKIRTS"), reapply = s("CHANGE_SKIRTS2");
    if (!s.error.empty()) return false;
    if (register_native_entry(init, [](gsp_t *c) { return init_skirts(c) ? returns(c) : 1; }, "INIT_SKIRTS") &&
        register_native_entry(change, change_skirts<false>, "CHANGE_SKIRTS") &&
        register_native_entry(reapply, change_skirts<true>, "CHANGE_SKIRTS2") &&
        register_native_entry(skirts.retry, resume_skirt_upload, "CHANGE_SKIRTS: retry")) return true;
    s.error = "cannot register ring skirt tasks";
    return false;
}

bool register_palette_fades(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_queue(s);
    bind_fade_data(s);
    tasks.sleep = s("PRCSLP");
    tasks.die = s("SUCIDE");
    tasks.fade_wake = s("PAL::__blk76.empty_pal.wake");
    const auto up = s("fade_up"), down = s("fade_down"), up_half = s("fade_up_half"),
               down_half = s("fade_down_half"), configured = s("do_fade");
    if (!error.empty()) return false;
    if (register_native_entry(up, start_fade<PaletteFade::up>, "fade_up") &&
        register_native_entry(down, start_fade<PaletteFade::down>, "fade_down") &&
        register_native_entry(up_half, start_fade<PaletteFade::up_half>, "fade_up_half") &&
        register_native_entry(down_half, start_fade<PaletteFade::down_half>, "fade_down_half") &&
        register_native_entry(configured, start_fade<PaletteFade::configured>, "do_fade") &&
        register_native_entry(tasks.fade_wake, resume_fade, "do_fade: wake")) return true;
    error = "cannot register palette fades";
    return false;
}

bool register_palette_cycles(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_lists(s);
    bind_palette_queue(s);
    tasks.sleep = s("PRCSLP");
    tasks.die = s("SUCIDE");
    tasks.buffer_find = s("UTIL::COLCYC.wake");
    tasks.buffer_step = s("UTIL::CCYCBSLP.wake");
    tasks.table_find = s("CYCLE_TABLE");
    tasks.table_step = s("UTIL::__blk45.loop.wake");
    const auto buffer = s("COLCYC");
    if (!error.empty()) return false;
    if (register_native_entry(buffer, wait_for_buffer, "COLCYC") &&
        register_native_entry(tasks.buffer_find, find_buffer, "COLCYC: find") &&
        register_native_entry(tasks.buffer_step, resume_buffer, "COLCYC: rotate") &&
        register_native_entry(tasks.table_find, find_table, "CYCLE_TABLE") &&
        register_native_entry(tasks.table_step, resume_table, "CYCLE_TABLE: advance")) return true;
    error = "cannot register palette cycles";
    return false;
}
} // namespace wwf::game
