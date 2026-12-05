// UTIL.ASM COLCYC and CYCLE_TABLE, the RAM-buffer and fixed-table color cycles.
#include "machine/reference_palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
struct {
    uint32_t sleep, die, buffer_find, buffer_step, table_find, table_step;
} cycle;
native::Probe buffer_shift("COLCYC: rotate buffer"), table_shift("color cycle: a step"), removed("CYCLE_TABLE: palette removed");

int wait_for_buffer(gsp_t *c)
{
    return sleep(c, cycle.sleep, 4, cycle.buffer_find);
}

int rotate_buffer(gsp_t *c)
{
    auto &r = c->r;
    native::hit(buffer_shift);
    r[A0] = r[A8];
    r[A1] = r[A10];
    r[A2] = rd_word(c, r[A13] + eq::mproc::PDATA);
    { Frame frame(c); queue_palette(c); }
    r[A8] -= 16;
    gsp_sub(c, r[A9], r[A8], 0);
    if (!c->c) r[A8] = gsp_ld(c, r[A13] + eq::mproc::PDATA + 32, 1);
    GSP_NZ(c, r[A11]);
    c->v = 0;
    return sleep(c, cycle.sleep, r[A11], cycle.buffer_step);
}

int start_buffer(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = r[A8];
    { Frame frame(c); find_palette(c); }
    if (c->z) return wait_for_buffer(c);
    const auto first = r[A10] >> 16;
    const auto count = (r[A10] & 0xffffu) - first;
    gsp_st(c, r[A13] + eq::mproc::PDATA, 0, count);
    r[A4] = count;
    r[A5] = r[A8] + (first + 1) * 16;
    r[A3] = r[A9];
    r[A8] = r[A6] = r[A9] + count * 16;
    // Two adjacent copies let the transfer read a whole rotated window.
    do {
        r[A7] = gsp_ld(c, r[A5], 0);
        r[A5] += c->fs[0];
        for (auto dest : {A3, A6}) {
            gsp_st(c, r[dest], 0, r[A7]);
            r[dest] += c->fs[0];
        }
    } while (--r[A4]);
    r[A10] = gsp_add(c, first, r[A0] & ~255u, 0);
    gsp_st(c, r[A13] + eq::mproc::PDATA + 32, 1, r[A8]);
    return rotate_buffer(c);
}

int queue_table_step(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = gsp_ld(c, r[A12], 1);
    r[A1] = gsp_ld(c, r[A12] + c->fs[1], 1);
    r[A0] = gsp_ld(c, r[A1], 1);
    if (gsp_sub(c, r[A14], r[A0], 0)) {
        native::hit(removed);
        return die(c, cycle.die);
    }
    native::hit(table_shift);
    r[A1] = r[A8];
    r[A0] = r[A9];
    r[A2] = rd_word(c, r[A13] + eq::mproc::PDATA);
    { Frame frame(c); queue_palette(c); }
    GSP_NZ(c, r[A11]);
    c->v = 0;
    return sleep(c, cycle.sleep, r[A11], cycle.table_step);
}

int advance_table(gsp_t *c)
{
    auto &r = c->r;
    r[A9] += 16;
    const auto color = rd_word(c, r[A9]);
    if (static_cast<int32_t>(color) < 0 || color == rd_word(c, r[A13] + eq::mproc::PDATA + 16))
        r[A9] = r[A10];
    return queue_table_step(c);
}

int start_table(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = r[A9];
    { Frame frame(c); find_palette(c); }
    if (c->z) {
        GSP_NZ(c, 60u);
        c->v = 0;
        return sleep(c, cycle.sleep, 60, cycle.table_find);
    }
    const auto slot = r[A14] - eq::sys::PALRSIZ;
    const auto palette = gsp_ld(c, slot, 1);
    for (auto value : {slot, palette}) {
        r[A12] -= c->fs[1];
        gsp_st(c, r[A12], 1, value);
    }
    const auto first = r[A8] >> 16;
    gsp_st(c, r[A13] + eq::mproc::PDATA, 0, r[A8]);
    r[A2] = rd_word(c, r[A10]);
    gsp_st(c, r[A13] + eq::mproc::PDATA + 16, 0, r[A2]);
    r[A8] = (r[A0] & ~255u) + first;
    r[A9] = r[A10];
    return queue_table_step(c);
}
}

bool register_palette_cycles(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_lists(s);
    bind_palette_queue(s);
    cycle = {s("PRCSLP"), s("SUCIDE"), s("UTIL::COLCYC.wake"), s("UTIL::CCYCBSLP.wake"),
             s("CYCLE_TABLE"), s("UTIL::__blk45.loop.wake")};
    const auto buffer = s("COLCYC");
    if (!error.empty()) return false;
    struct Entry { uint32_t address; gsp_native_fn run; const char *name; };
    const Entry entries[] = {{buffer, wait_for_buffer, "COLCYC"}, {cycle.buffer_find, start_buffer, "COLCYC: find"},
                             {cycle.buffer_step, rotate_buffer, "COLCYC: rotate"}, {cycle.table_find, start_table, "CYCLE_TABLE"},
                             {cycle.table_step, advance_table, "CYCLE_TABLE: advance"}};
    for (const auto &entry : entries)
        if (!register_native_entry(entry.address, entry.run, entry.name)) {
            error = "cannot register palette cycles";
            return false;
        }
    return true;
}
}
