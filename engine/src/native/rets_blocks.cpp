// Blocks that are only `rets` right after a call, in every module (tools/rets_blocks.py: rets_blocks_tables.inc). The
// original returns into them when native code handed a call over to it; this entry keeps that return native. The
// body does not depend on the address (charge the block, pop the return address), so one function serves all of
// them. Registered last: an address native code already registers keeps its own entry.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

#include "native/rets_blocks_tables.inc"

Probe p_rets_block("rets block after a call (generic)");

bool rets_block(gsp_t *c, Blocks &blk)
{
    hit(p_rets_block);
    if (!blk(c->pc, 1)) return false;                               // the entry block (GSP_NATIVE set pc): only charged
    leaf_rets(c);
    return true;
}

// SLEEPK blocks that wake native code (tools/sleep_blocks.py): [clr a11 /] movk K,a0 / calla PRCSLP.
struct SleepBlock {
    uint32_t addr, clr, k, wake;
};
#include "native/sleep_blocks_tables.inc"
constexpr size_t N_SB = sizeof(sleep_blocks) / sizeof(sleep_blocks[0]);
Probe p_sleep_block("SLEEPK block waking native code (generic)");
template <size_t K>
bool sleep_block(gsp_t *c, Blocks &blk)
{
    const SleepBlock &b = sleep_blocks[K];
    hit(p_sleep_block);
    if (!blk(b.addr, 2 + b.clr)) return false;
    if (b.clr) {
        c->r[11] = 0;
        c->z = 1;
    }
    c->r[0] = b.k;                                                  // movk
    call_original(c, 0xFF818480u, b.wake);                          // calla PRCSLP
    return false;
}
template <size_t... K>
bool register_sleep_blocks(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<sleep_block<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++) {
        if (gsp_native_find(sleep_blocks[k].addr)) continue;
        if (!register_unless_taken(sleep_blocks[k].addr, 1, fns[k], "SLEEPK block (generic)")) {
            error = "cannot register the generic SLEEPK blocks";
            return false;
        }
    }
    return true;
}

}  // namespace

bool register_rets_blocks(const SymbolLookup &sym, std::string &error)
{
    if (sym("PRCSLP") != 0xFF818480u) {
        error = "MPROC.ASM is not laid out as expected (PRCSLP for the generic SLEEPK blocks)";
        return false;
    }
    if (!register_sleep_blocks(std::make_index_sequence<N_SB>{}, error)) return false;
    for (uint32_t a : rets_blocks) {
        if (gsp_native_find(a)) continue;
        if (!register_unless_taken(a, 1, leaf_entry<rets_block>, "rets after a call (generic)")) {
            error = "cannot register the generic rets blocks";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::native
