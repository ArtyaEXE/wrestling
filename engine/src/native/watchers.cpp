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

// ---- the mode wait loops (tools/modewait.py): SLEEPK 1 at LP0, then a chain of field tests from LP ----------------
enum MwKind : uint8_t { OP_LD, OP_CMPI, OP_JZ, OP_JNZ };
struct MwOp {
    MwKind kind;
    uint32_t x;    // OP_LD: the field offset; OP_CMPI: the constant; OP_JZ / OP_JNZ: the target
    uint32_t y;    // OP_LD: the field size (0 word, 1 long)
};
struct MwBlock {
    uint32_t addr;
    int32_t n;
    uint16_t first, count;
};
struct ModeWait {
    uint32_t lp0, lp, end;
    uint16_t first, count;
    const char *mod;
    uint32_t sleep;
};
#include "native/modewait_tables.inc"
constexpr size_t N_MW = sizeof(mode_waits) / sizeof(mode_waits[0]);
constexpr size_t N_MWB = sizeof(mw_blocks) / sizeof(mw_blocks[0]);

Probe p_mw_wait("mode wait: still waiting"), p_mw_out("mode wait: on (handed over)");

// Wait loop w from LP0 (block < 0) or from its chain block `block`.
bool mw_at(gsp_t *c, Blocks &blk, const ModeWait &w, int block)
{
    for (;;) {
        if (block < 0) {
            LEAF_BLK(w.lp0, 2);                                     // SLEEPK n
            c->r[A0] = w.sleep;                                     // movk
            call_original(c, PRCSLP_A, w.lp);
            return false;
        }
        const MwBlock &b = mw_blocks[w.first + block];
        LEAF_BLK(b.addr, b.n);
        uint32_t target = 0;
        for (int k = 0; k < b.count && !target; k++) {
            const MwOp &o = mw_ops[b.first + k];
            switch (o.kind) {
            case OP_LD: c->r[A0] = mov_ld(c, c->r[A8] + o.x, static_cast<int>(o.y)); break;
            case OP_CMPI: gsp_sub(c, c->r[A0], o.x, 0); break;
            case OP_JZ:
                if (c->z) target = o.x;
                break;
            case OP_JNZ:
                if (!c->z) target = o.x;
                break;
            }
        }
        if (!target) {                                              // falls through
            if (block + 1 < w.count) {
                block++;
                continue;
            }
            target = w.end;
        }
        if (target == w.lp0) {
            hit(p_mw_wait);
            block = -1;
            continue;
        }
        int next = -1;
        for (int k = 0; k < w.count; k++)
            if (mw_blocks[w.first + k].addr == target) next = k;
        if (next < 0) {
            hit(p_mw_out);
            c->pc = target;
            return false;
        }
        block = next;
    }
}

int mw_wait_of_block(size_t b)
{
    for (size_t w = 0; w < N_MW; w++)
        if (b >= mode_waits[w].first && b < static_cast<size_t>(mode_waits[w].first + mode_waits[w].count))
            return static_cast<int>(w);
    return -1;
}

template <size_t K>
bool mw_entry_leaf(gsp_t *c, Blocks &blk)
{
    if (K < N_MW) return mw_at(c, blk, mode_waits[K], -1);
    const size_t b = K - N_MW;
    const ModeWait &w = mode_waits[mw_wait_of_block(b)];
    return mw_at(c, blk, w, static_cast<int>(b - w.first));
}

template <size_t... K>
bool register_all_mw(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<mw_entry_leaf<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++) {
        const uint32_t addr = k < N_MW ? mode_waits[k].lp0 : mw_blocks[k - N_MW].addr;
        if (!register_unless_taken(addr, 1, fns[k], "mode wait loop (LP0 or a chain block)")) {
            error = "cannot register native mode wait loops";
            return false;
        }
    }
    return true;
}

// ---- AWARD.ASM PUPWAITSWITCH instances (tools/pupwait.py): the powerup code watchers. SLEEPK 1 (A); a11 runs out:
// FAIL (B); the new buttons | the new stick << 5 of player a8 (C, D); nothing: A again (E); not exactly SW: A again,
// else on at NEXT (F). FAIL and NEXT through the dispatcher.
struct PupWait {
    uint32_t a, b, c, d, e, f, fail, next, sw;
};
#include "native/pupwait_tables.inc"
constexpr size_t N_PW = sizeof(pup_waits) / sizeof(pup_waits[0]);
Probe p_pw_wait("PUPWAITSWITCH: a tick"), p_pw_fail("PUPWAITSWITCH: timed out"), p_pw_ok("PUPWAITSWITCH: the input");

bool pw_at(gsp_t *c, Blocks &blk, const PupWait &w, int part)
{
    switch (part) {
    case 0: break;
    case 1: goto B;
    case 2: goto C;
    case 3: goto D;
    case 4: goto E;
    case 5: goto F;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(w.a, 2);
        c->r[A0] = 1;                                               // SLEEPK 1
        call_original(c, PRCSLP_A, w.b);
        return false;
    B:
        hit(p_pw_wait);
        LEAF_BLK(w.b, 2);
        c->r[A11] = gsp_sub(c, c->r[A11], 1, 0);                    // dec a11
        if (c->z) {
            hit(p_pw_fail);
            c->pc = w.fail;
            return false;
        }
    C:
        LEAF_BLK(w.c, 2);
        c->r[A0] = mov(c, c->r[A8]);
        if (!call_leaf(c, w.d, get_but_val_down)) return false;
    D:
        LEAF_BLK(w.d, 3);
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A0] = mov(c, c->r[A8]);
        if (!call_leaf(c, w.e, get_stick_val_down)) return false;
    E:
        LEAF_BLK(w.e, 3);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] |= c->r[A1];
        c->z = c->r[A0] == 0;
        if (c->z) continue;
    F:
        LEAF_BLK(w.f, 2);
        gsp_sub(c, c->r[A0], w.sw, 0);
        if (!c->z) continue;
        hit(p_pw_ok);
        c->pc = w.next;
        return false;
    }
}
template <size_t K>
bool pw_entry(gsp_t *c, Blocks &blk)
{
    return pw_at(c, blk, pup_waits[K / 6], K % 6);
}
template <size_t... K>
bool register_all_pw(std::index_sequence<K...>, std::string &error)
{
    const gsp_native_fn fns[] = {leaf_entry<pw_entry<K>>...};
    for (size_t k = 0; k < sizeof...(K); k++) {
        const PupWait &w = pup_waits[k / 6];
        const uint32_t addrs[6] = {w.a, w.b, w.c, w.d, w.e, w.f};
        if (!register_unless_taken(addrs[k % 6], 1, fns[k], "PUPWAITSWITCH (a block of an instance)")) {
            error = "cannot register native PUPWAITSWITCH";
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
           register_all_wsp(std::make_index_sequence<N_WSP>{}, error) &&
           register_all_mw(std::make_index_sequence<N_MW + N_MWB>{}, error) &&
           register_all_pw(std::make_index_sequence<N_PW * 6>{}, error);
}

}  // namespace wwf::native
