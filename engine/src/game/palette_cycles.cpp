// The two UTIL.ASM color cycles queue a buffer window or a frame from a fixed color table.
#include "game/palette_tasks.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::mproc;
native::Probe buffer_shift("COLCYC: rotate buffer"), table_shift("color cycle: a step"),
              removed("CYCLE_TABLE: palette removed");
}

bool start_buffer_cycle(gsp_t *c, ProcessTask &task)
{
    auto &cycle = task.locals;
    const auto slot = find_palette_slot(c, cycle.a8);
    if (!slot) return false;
    const auto first = cycle.a10 >> 16;
    const auto count = (cycle.a10 & 0xffffu) - first;
    const auto data = task.slot + P::PDATA;
    const auto source = cycle.a8 + (first + 1) * 16;
    wr_word(c, data, count);
    cycle.a8 = cycle.a9 + count * 16;
    // Two adjacent copies let vblank read a whole rotated window.
    for (unsigned i = 0; i < count; ++i) {
        const auto offset = i * 16;
        const auto color = read_raw(c, source + offset, 16);
        wr_word(c, cycle.a9 + offset, color);
        wr_word(c, cycle.a8 + offset, color);
    }
    cycle.a10 = (slot->bank << 8) + first;
    wr_long(c, data + 32, cycle.a8);
    return true;
}

void queue_buffer_cycle(gsp_t *c, ProcessTask &task)
{
    auto &cycle = task.locals;
    native::hit(buffer_shift);
    const auto data = task.slot + P::PDATA;
    queue_palette_transfer(c, cycle.a8, cycle.a10, read_raw(c, data, 16));
    cycle.a8 -= 16;
    if (cycle.a8 <= cycle.a9) cycle.a8 = rd_long(c, data + 32);
}

std::optional<PaletteBinding> start_table_cycle(gsp_t *c, ProcessTask &task)
{
    auto &cycle = task.locals;
    const auto slot = find_palette_slot(c, cycle.a9);
    if (!slot) return std::nullopt;
    const auto data = task.slot + P::PDATA;
    const PaletteBinding binding{slot->address, cycle.a9};
    wr_word(c, data, cycle.a8);
    wr_word(c, data + 16, read_raw(c, cycle.a10, 16));
    cycle.a8 = (slot->bank << 8) + (cycle.a8 >> 16);
    cycle.a9 = cycle.a10;
    return binding;
}

bool queue_table_cycle(gsp_t *c, const ProcessTask &task, PaletteBinding binding)
{
    if (rd_long(c, binding.slot) != binding.source) {
        native::hit(removed);
        return false;
    }
    native::hit(table_shift);
    queue_palette_transfer(c, task.locals.a9, task.locals.a8, read_raw(c, task.slot + P::PDATA, 16));
    return true;
}

void advance_table_cycle(gsp_t *c, ProcessTask &task)
{
    auto &cycle = task.locals;
    cycle.a9 += 16;
    const auto color = read_raw(c, cycle.a9, 16);
    if ((color & 0x8000u) || color == read_raw(c, task.slot + P::PDATA + 16, 16))
        cycle.a9 = cycle.a10;
}
}
