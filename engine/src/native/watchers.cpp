// The special moves' input watchers in the wrestler modules: every WAITSWITCH_DWN (MACROS.H) instance, from the table
// tools/watchers.py builds out of gen/c (watchers_tables.inc). An instance waits a tick at a time (SLEEPK 1) for a
// stick / button combination:
//   A  SLEEPK 1
//   B  a11 counts down: at 0, FAIL
//   C  a special move already started (SPECIAL_MOVE_ADDR): FAIL
//   D  the new buttons (<< 4) | the new stick, ANDed with the instance's value: nothing, A again
//   E  not exactly SWITCHES: FAIL; else on at NEXT
// Each of the five blocks is a native entry (the original's GSP_NATIVE does not set pc: one function per address).
// FAIL and NEXT go on through the dispatcher (the original's code there, or native code registered there).
#include "native/native.h"

#include <string>
#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

struct WaitSwitch {
    uint32_t a, b, c, d, e, next, fail, andv, sw;
    const char *mod;
};
struct WsPrefix {
    uint32_t addr, val, clr, inst;
};
#include "native/watchers_tables.inc"
constexpr size_t N_WS = sizeof(wait_switches) / sizeof(wait_switches[0]);

constexpr uint32_t PRCSLP_A = 0xFF818480u, SPECIAL_MOVE_ADDR = 0x930, BUT_VAL_DOWN = 0xBA0, STICK_REL_NEW = 0xC00;

Probe p_ws_wait("WAITSWITCH_DWN: nothing yet"), p_ws_timeout("WAITSWITCH_DWN: timed out"),
    p_ws_special("WAITSWITCH_DWN: a special move on"), p_ws_wrong("WAITSWITCH_DWN: a wrong input"),
    p_ws_ok("WAITSWITCH_DWN: the input");

// The instance from its block `part` (0..4 = A..E).
bool ws_at(gsp_t *c, Blocks &blk, const WaitSwitch &w, int part)
{
    switch (part) {
    case 0: break;
    case 1: goto b;
    case 2: goto cc;
    case 3: goto d;
    case 4: goto e;
    default: return false;
    }
a:
    LEAF_BLK(w.a, 2);                                               // SLEEPK 1
    c->r[A0] = 1;                                                   // movk
    call_original(c, PRCSLP_A, w.b);
    return false;
b:
    LEAF_BLK(w.b, 2);
    c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);                        // dec a11
    if (c->z) {
        hit(p_ws_timeout);
        c->pc = w.fail;
        return false;
    }
cc:
    LEAF_BLK(w.c, 2);
    c->r[A0] = mov_ld(c, c->r[A8] + SPECIAL_MOVE_ADDR, 1);
    if (!c->z) {
        hit(p_ws_special);
        c->pc = w.fail;
        return false;
    }
d:
    LEAF_BLK(w.d, 6);
    c->r[A0] = mov_ld(c, c->r[A8] + BUT_VAL_DOWN, 0);
    c->r[A0] = gsp_sll(c, c->r[A0], 4);
    c->r[A1] = mov_ld(c, c->r[A8] + STICK_REL_NEW, 0);
    c->r[A0] |= c->r[A1];
    c->z = c->r[A0] == 0;
    c->r[A0] &= w.andv;                                             // andni MASK
    c->z = c->r[A0] == 0;
    if (c->z) {
        hit(p_ws_wait);
        goto a;
    }
e:
    LEAF_BLK(w.e, 2);
    gsp_sub(c, c->r[A0], w.sw, 0);                                  // cmpi SWITCHES,a0
    if (!c->z) {
        hit(p_ws_wrong);
        c->pc = w.fail;
        return false;
    }
    hit(p_ws_ok);
    c->pc = w.next;
    return false;
}

template <size_t K>
bool ws_entry_leaf(gsp_t *c, Blocks &blk)
{
    return ws_at(c, blk, wait_switches[K / 5], static_cast<int>(K % 5));
}

// The block before an instance that sets a11 (its timeout) and falls into the instance.
constexpr size_t N_WSP = sizeof(ws_prefixes) / sizeof(ws_prefixes[0]);
template <size_t K>
bool ws_prefix_leaf(gsp_t *c, Blocks &blk)
{
    const WsPrefix &p = ws_prefixes[K];
    LEAF_BLK(p.addr, 1);
    if (p.clr) {
        c->r[A11] = 0;
        c->z = 1;
    } else {
        c->r[A11] = mov(c, p.val);
    }
    return ws_at(c, blk, wait_switches[p.inst], 0);
}
template <size_t... K>
bool register_all_wsp(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<ws_prefix_leaf<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++)
        if (!register_unless_taken(ws_prefixes[k].addr, 1, fns[k], "WAITSWITCH_DWN: the a11 setup before it")) {
            error = "cannot register native WAITSWITCH_DWN prefixes";
            return false;
        }
    return true;
}

template <size_t... K>
bool register_all_ws(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<ws_entry_leaf<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++) {
        const WaitSwitch &w = wait_switches[k / 5];
        const uint32_t addrs[5] = {w.a, w.b, w.c, w.d, w.e};
        if (!register_unless_taken(addrs[k % 5], 1, fns[k], "WAITSWITCH_DWN (a block of an instance)")) {
            error = std::string("cannot register native WAITSWITCH_DWN in ") + w.mod;
            return false;
        }
    }
    return true;
}

}  // namespace

bool register_watchers(const SymbolLookup &sym, std::string &error)
{
    if (sym("PRCSLP") != PRCSLP_A) {
        error = "MPROC.ASM is not laid out as expected (PRCSLP for WAITSWITCH_DWN)";
        return false;
    }
    return register_all_ws(std::make_index_sequence<N_WS * 5>{}, error) &&
           register_all_wsp(std::make_index_sequence<N_WSP>{}, error);
}

}  // namespace wwf::native
