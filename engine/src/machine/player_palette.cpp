#include "game/palette_tasks.h"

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
} // namespace

bool register_board_palette_transfer(const Symbols &, std::string &) { return true; }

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
    if (gsp_native_register_entry(up, start_fade<PaletteFade::up>, "fade_up") &&
        gsp_native_register_entry(down, start_fade<PaletteFade::down>, "fade_down") &&
        gsp_native_register_entry(up_half, start_fade<PaletteFade::up_half>, "fade_up_half") &&
        gsp_native_register_entry(down_half, start_fade<PaletteFade::down_half>, "fade_down_half") &&
        gsp_native_register_entry(configured, start_fade<PaletteFade::configured>, "do_fade") &&
        gsp_native_register_entry(tasks.fade_wake, resume_fade, "do_fade: wake")) return true;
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
    if (gsp_native_register_entry(buffer, wait_for_buffer, "COLCYC") &&
        gsp_native_register_entry(tasks.buffer_find, find_buffer, "COLCYC: find") &&
        gsp_native_register_entry(tasks.buffer_step, resume_buffer, "COLCYC: rotate") &&
        gsp_native_register_entry(tasks.table_find, find_table, "CYCLE_TABLE") &&
        gsp_native_register_entry(tasks.table_step, resume_table, "CYCLE_TABLE: advance")) return true;
    error = "cannot register palette cycles";
    return false;
}
} // namespace wwf::game
