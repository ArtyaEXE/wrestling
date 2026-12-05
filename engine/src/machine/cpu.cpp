// TMS34010 dispatch, traps, interrupts and native entry registration (T4 of docs/TRANSLATOR.md).
#include "cpu/gsp.h"

#include <cstring>
#include <unordered_set>

namespace {

const gsp_module *module_at(uint32_t pc)
{
    int lo = 0, hi = gsp_nmodules - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const gsp_module &m = gsp_modules[mid];
        if (pc < m.start) hi = mid - 1;
        else if (pc >= m.end) lo = mid + 1;
        else return &m;
    }
    return nullptr;
}

// The highest-priority interrupt that is pending, enabled and allowed (IE) as a trap number, or -1.
int pending_trap(const gsp_t *c)
{
    const uint16_t p = static_cast<uint16_t>(c->io[0x11] & c->io[0x12]);
    if (!(c->st_rest & GSP_ST_IE) || !p) return -1;
    if (p & GSP_INT_HI) return 9;
    if (p & GSP_INT_DI) return 10;
    if (p & GSP_INT_WV) return 11;
    if (p & GSP_INT_X1) return 1;
    if (p & GSP_INT_X2) return 2;
    return -1;
}

constexpr int kMaxNatives = 4096;
gsp_native natives[kMaxNatives];  // by address
std::unordered_set<uint32_t> direct_entries;

void dispatch(gsp_t *c)
{
    const uint32_t pc = c->pc;
    if (gsp_native_count && direct_entries.count(pc)) {
        if (gsp_irq_ready(c)) return;
        GSP_NATIVE(c, pc);
        gsp_unimplemented(c, pc, "direct C++ entry declined");
        return;
    }
    if (const auto *m = module_at(pc)) m->fn(c);
    else gsp_unimplemented(c, pc, "jump to an address outside the game's code");
}


}  // namespace

extern "C" {

uint8_t *gsp_ram;
int gsp_native_count;

void gsp_reset(gsp_t *c)
{
    gsp_hw *hw = c->hw;
    const auto audio_ram_base = c->audio_ram_base;
    const auto process_ram_base = c->process_ram_base;
    const auto object_ram_base = c->object_ram_base;
    const auto draw_ram_base = c->draw_ram_base;
    const auto draw_cursor_address = c->draw_cursor_address;
    const auto palette_ram_base = c->palette_ram_base;
    const auto frame_timing_base = c->frame_timing_base;
    const auto roster_ram_base = c->roster_ram_base;
    const auto camera_ram_base = c->camera_ram_base;
    auto *trace = c->trace;
    void *trace_user = c->trace_user;
    auto *profile = c->block_profile;
    auto *call_profile = c->call_profile;
    std::memset(c, 0, sizeof *c);
    c->hw = hw;
    c->audio_ram_base = audio_ram_base;
    c->process_ram_base = process_ram_base;
    c->object_ram_base = object_ram_base;
    c->draw_ram_base = draw_ram_base;
    c->draw_cursor_address = draw_cursor_address;
    c->palette_ram_base = palette_ram_base;
    c->frame_timing_base = frame_timing_base;
    c->roster_ram_base = roster_ram_base;
    c->camera_ram_base = camera_ram_base;
    c->trace = trace;
    c->trace_user = trace_user;
    c->block_profile = profile;
    c->call_profile = call_profile;
    c->fs[0] = c->fs[1] = 32;
    c->pc = gsp_trap_target(c, 0);
}

void gsp_trap(gsp_t *c, int n, uint32_t return_pc)
{
    ++c->traps;
    gsp_push(c, return_pc);
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~(GSP_ST_IE | GSP_ST_PBX);
    c->pc = gsp_trap_target(c, n);
}

void gsp_unimplemented(gsp_t *c, uint32_t pc, const char *what)
{
    c->fault = what;
    c->fault_pc = pc;
    c->stop = 1;
}

void gsp_run(gsp_t *c, int32_t budget)
{
    const auto outer_slice = c->running_slice;
    c->running_slice = GSP_FRAME_SLICE;
    c->budget = budget;
    while (c->budget > 0 && !c->stop) {
        const int t = pending_trap(c);
        if (t >= 0) gsp_trap(c, t, c->pc);
        c->hist[c->hist_pos++ & 63] = c->pc;
        if (c->trace) c->trace(c, c->trace_user);
        const int32_t before = c->budget;
        ++c->frame_dispatches;
        dispatch(c);
        c->executed += static_cast<uint64_t>(before - c->budget);
    }
    c->running_slice = outer_slice;
}

static int run_until(gsp_t *c, uint32_t addr, uint32_t stop, bool service_pending)
{
    constexpr int32_t kLimit = 20000000;  // code that does not get there (a sleep, a loop): the machine stops
    const auto outer_slice = c->running_slice;
    c->running_slice = GSP_SYNC_CALL;  // The caller may need to stop exactly at a saved process continuation.
    const int32_t saved = c->budget;
    c->pc = addr;
    c->budget = kLimit;
    while (!c->stop && (c->pc != stop || (service_pending && gsp_irq_ready(c)))) {
        if (c->budget <= 0) {
            c->fault = "code run from native code did not come back";
            c->fault_pc = addr;
            c->stop = 1;
            break;
        }
        const int t = pending_trap(c);
        if (t >= 0) gsp_trap(c, t, c->pc);
        const int32_t before = c->budget;
        ++c->sync_dispatches;
        dispatch(c);
        c->executed += static_cast<uint64_t>(before - c->budget);
    }
    c->budget = saved;
    c->running_slice = outer_slice;
    return c->stop ? 0 : 1;
}

int gsp_run_until(gsp_t *c, uint32_t addr, uint32_t stop)
{
    return run_until(c, addr, stop, false);
}

int gsp_service_interrupt(gsp_t *c, uint32_t return_pc)
{
    if (!gsp_irq_ready(c)) return 1;
    // Completing a DMA command can immediately raise X1 again, before the interrupted instruction runs.
    return run_until(c, return_pc, return_pc, true);
}

int gsp_call(gsp_t *c, uint32_t addr)
{
    ++c->sync_calls;
    if (c->call_profile) c->call_profile->record(c->call_profile->user, addr);
    gsp_push(c, kGspBack);  // a return address no code has: the routine's RETS lands there
    return gsp_run_until(c, addr, kGspBack);
}

int gsp_native_register(uint32_t addr, int32_t max_insns, gsp_native_fn fn, const char *name)
{
    if (gsp_native_count >= kMaxNatives || !fn || max_insns < 1) return 0;
    int i = gsp_native_count;
    while (i > 0 && natives[i - 1].addr > addr) i--;
    if (i > 0 && natives[i - 1].addr == addr) return 0;
    std::memmove(&natives[i + 1], &natives[i], static_cast<size_t>(gsp_native_count - i) * sizeof natives[0]);
    natives[i] = gsp_native{addr, max_insns, fn, name, 0, 0};
    gsp_native_count++;
    return 1;
}

int gsp_native_register_entry(uint32_t addr, gsp_native_fn fn, const char *name)
{
    if (!gsp_native_register(addr, 1, fn, name)) return 0;
    direct_entries.insert(addr);
    return 1;
}

void gsp_native_clear(void)
{
    gsp_native_count = 0;
    direct_entries.clear();
}

gsp_native *gsp_native_find(uint32_t addr)
{
    int lo = 0, hi = gsp_native_count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (natives[mid].addr < addr) lo = mid + 1;
        else if (natives[mid].addr > addr) hi = mid - 1;
        else return &natives[mid];
    }
    return nullptr;
}

gsp_native *gsp_native_find_entry(uint32_t addr)
{
    return direct_entries.count(addr) ? gsp_native_find(addr) : nullptr;
}

const gsp_native *gsp_native_list(int *n)
{
    *n = gsp_native_count;
    return natives;
}

}  // extern "C"
