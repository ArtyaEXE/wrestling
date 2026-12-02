// The engine's TMS34010 runtime (cpu/gsp.h): the dispatcher, traps and interrupts, the native code's table, multiply
// and divide. Written for the engine (T4 of docs/TRANSLATOR.md).
#include "cpu/gsp.h"

#include <cstring>
#include <unordered_set>

namespace {

constexpr uint32_t vector(int n) { return 0xFFFFFFE0u - 32u * static_cast<uint32_t>(n); }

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

bool is_pair(int r) { return (r & 1) == 0; }  // an even register: the pair r:r+1

}  // namespace

extern "C" {

uint8_t *gsp_ram;
int gsp_native_count;

void gsp_reset(gsp_t *c)
{
    gsp_hw *hw = c->hw;
    auto *trace = c->trace;
    void *trace_user = c->trace_user;
    auto *profile = c->block_profile;
    auto *call_profile = c->call_profile;
    std::memset(c, 0, sizeof *c);
    c->hw = hw;
    c->trace = trace;
    c->trace_user = trace_user;
    c->block_profile = profile;
    c->call_profile = call_profile;
    c->fs[0] = c->fs[1] = 32;
    c->pc = gsp_rd(c, vector(0), 32);
}

void gsp_trap(gsp_t *c, int n, uint32_t return_pc)
{
    ++c->traps;
    gsp_push(c, return_pc);
    gsp_push(c, gsp_get_st(c));
    c->st_rest &= ~(GSP_ST_IE | GSP_ST_PBX);
    c->pc = gsp_rd(c, vector(n), 32);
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

// MPYS: the source sign-extended from field 1's size; the product to the pair (even rd) or its low half.
void gsp_mpys(gsp_t *c, int rs, int rd)
{
    const int64_t p = static_cast<int64_t>(static_cast<int32_t>(gsp_sext(c->r[rs], c->fs[1]))) *
                      static_cast<int32_t>(c->r[rd]);
    if (is_pair(rd)) {
        c->r[rd] = static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32);
        c->r[rd + 1] = static_cast<uint32_t>(p);
    } else {
        c->r[rd] = static_cast<uint32_t>(p);
    }
    c->n = static_cast<uint8_t>(p < 0);
    c->z = static_cast<uint8_t>(p == 0);
}

void gsp_mpyu(gsp_t *c, int rs, int rd)
{
    const uint64_t p = static_cast<uint64_t>(gsp_zext(c->r[rs], c->fs[1])) * c->r[rd];
    if (is_pair(rd)) {
        c->r[rd] = static_cast<uint32_t>(p >> 32);
        c->r[rd + 1] = static_cast<uint32_t>(p);
    } else {
        c->r[rd] = static_cast<uint32_t>(p);
    }
    c->z = static_cast<uint8_t>(p == 0);
}

// DIVS: the pair (even rd) by rs, quotient to rd and remainder to rd+1; overflow or 0 sets V and leaves them.
void gsp_divs(gsp_t *c, int rs, int rd)
{
    const int32_t d = static_cast<int32_t>(c->r[rs]);
    if (is_pair(rd)) {
        const int64_t num = static_cast<int64_t>(static_cast<uint64_t>(c->r[rd]) << 32 | c->r[rd + 1]);
        if (d == 0) {
            c->v = 1;
            return;
        }
        const int64_t q = num / d, r = num % d;
        if (q > INT32_MAX || q < INT32_MIN) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(q);
        c->r[rd + 1] = static_cast<uint32_t>(r);
    } else {
        const int32_t num = static_cast<int32_t>(c->r[rd]);
        if (d == 0 || (num == INT32_MIN && d == -1)) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(num / d);
    }
    c->v = 0;
    GSP_NZ(c, c->r[rd]);
}

void gsp_divu(gsp_t *c, int rs, int rd)
{
    const uint32_t d = c->r[rs];
    if (d == 0) {
        c->v = 1;
        return;
    }
    if (is_pair(rd)) {
        const uint64_t num = static_cast<uint64_t>(c->r[rd]) << 32 | c->r[rd + 1];
        const uint64_t q = num / d;
        if (q > 0xFFFFFFFFu) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(q);
        c->r[rd + 1] = static_cast<uint32_t>(num % d);
    } else {
        c->r[rd] /= d;
    }
    c->v = 0;
    c->z = static_cast<uint8_t>(c->r[rd] == 0);
}

void gsp_mods(gsp_t *c, int rs, int rd)
{
    const int32_t d = static_cast<int32_t>(c->r[rs]), num = static_cast<int32_t>(c->r[rd]);
    if (d == 0 || (num == INT32_MIN && d == -1)) {
        c->v = 1;
        return;
    }
    c->r[rd] = static_cast<uint32_t>(num % d);
    c->v = 0;
    GSP_NZ(c, c->r[rd]);
}

void gsp_modu(gsp_t *c, int rs, int rd)
{
    if (c->r[rs] == 0) {
        c->v = 1;
        return;
    }
    c->r[rd] %= c->r[rs];
    c->v = 0;
    c->z = static_cast<uint8_t>(c->r[rd] == 0);
}

}  // extern "C"
