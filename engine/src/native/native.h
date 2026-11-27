// Native replacements of routines of the original game.
//
// Each replacement is registered at the routine's address (from the symbol table) and runs instead of the
// translated original whenever the routine is entered (gsp.h GSP_NATIVE). During the transition a replacement keeps the
// original's calling convention exactly: arguments and results in the registers the ASM uses, the flags its callers
// test, its stack and memory side effects, and the instruction budget it charges (so the machine state stays byte
// for byte the same as with the original code, which the natives_* tests check).
#pragma once
#include "native/interface.h"
#include <cstdint>
#include <initializer_list>
#include <string>

extern "C" {
#include "cpu/gsp.h"
}

namespace wwf::game {
bool moves_has(uint32_t addr);  // src/game/strikes.cpp: a chain or move the C++ runs
}

namespace wwf::native {

// Registration of old native code at an address the rewritten C++ (src/game) may have taken already: then nothing.
inline int register_unless_taken(uint32_t addr, int32_t max_insns, gsp_native_fn fn, const char *name)
{
    return gsp_native_find(addr) ? 1 : gsp_native_register(addr, max_insns, fn, name);
}

struct Registration {
    const char *label;     // the routine's label in the original source
    int32_t max_insns;     // instructions on its longest path (see gsp.h)
    gsp_native_fn fn;
};

// ---- helpers: the original's common instructions, with the same flags --------------------------------------------

// The instructions of the original path that the native code stands for (see gsp.h: GSP_ENTER charges per block).
// Instructions of the original that native code stood for (charge / enter): the native share of what ran.
extern uint64_t native_insns;
inline void charge(gsp_t *c, int32_t n)
{
    c->budget -= n;
    native_insns += (uint64_t)n;
}

// ---- handing over to the original ----------------------------------------------------------------------------------
// Native code mirrors the original's blocks (the `case` entries in gen/c, each with GSP_ENTER(c, addr, n)). The first
// block is checked by GSP_NATIVE itself (register with max_insns 1), so the function charges it with charge(). Every
// further block starts with ENTER(c, addr, n): where the original would stop at that block (time slice used up, or an
// interrupt waiting) the native code stops there too and the ORIGINAL code goes on from that block later. That is
// exact as long as registers and memory at each block boundary are the original's, which is the rule anyway.
// Checking (WWF_BLK_CHECK=blocks.txt of the generated code): every block native code enters or charges must be a
// block of the generated code with that instruction count; mismatches are logged (native.cpp).
extern bool blk_checking;
void blk_check(uint32_t block, int32_t n, uint32_t pc);
inline bool enter(gsp_t *c, uint32_t block, int32_t n)
{
    if (blk_checking) blk_check(block, n, c->pc);
    if (c->budget <= 0 || gsp_irq_ready(c)) {
        c->pc = block;
        return false;
    }
    c->budget -= n;
    native_insns += (uint64_t)n;
    return true;
}
#define ENTER(c, block, n)                                   \
    do {                                                     \
        if (!::wwf::native::enter((c), (block), (n))) return 1; \
    } while (0)

// Block entry with the first block's rule built in, for code written as `if (!blk(addr, n)) return ...;`:
//  - the native entry of a routine (first = true): GSP_NATIVE checked the first block, it is only charged;
//  - subsequent blocks check the instruction budget and pending interrupts.
// A false return means the original goes on from that block (pc is set).
extern Probe p_native_stopped;
struct Blocks {
    gsp_t *c;
    bool first = true;
    bool operator()(uint32_t addr, int32_t n)
    {
        if (first) {
            first = false;
            if (blk_checking) blk_check(addr, n, c->pc);
            charge(c, n);
            return true;
        }
        if (enter(c, addr, n)) return true;
        hit(p_native_stopped);
        return false;
    }
};

// A native routine body: runs from its entry block to its RETS (c->pc = the popped return address); false if it
// stopped at a block.
using LeafFn = bool (*)(gsp_t *c, Blocks &blk);

// CALLA from native code into a routine that is still the original's: the return address goes on the stack and the
// routine runs; what follows the call runs at return_addr, either as the original or as a native continuation
// registered at that address (natives.txt lists it as 0x...). The native function returns this value.
inline int call_original(gsp_t *c, uint32_t target, uint32_t return_addr)
{
    gsp_push(c, return_addr);
    c->pc = target;
    return 1;
}

// The rest of the routine is not native (yet): the original goes on from `block` (its GSP_ENTER charges it).
inline int continue_original(gsp_t *c, uint32_t block)
{
    c->pc = block;
    return 1;
}

// MOVE to a register (from memory or a register): N and Z from the value, V cleared, C kept.
inline uint32_t mov(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}
// MOVE *addr,Rd using field size/extension `field` (0 or 1; field 1 is the game's 32-bit .L moves).
inline uint32_t mov_ld(gsp_t *c, uint32_t addr, int field) { return mov(c, gsp_ld(c, addr, field)); }

// Leaf bodies: `LEAF_BLK(addr, n);` gives up (returns false) where the original would stop.
#define LEAF_BLK(addr, n)     if (!blk((addr), (n))) return false
// RETS at the end of a leaf body.
inline void leaf_rets(gsp_t *c) { c->pc = gsp_pop(c); }
// The hooked entry of a leaf: GSP_NATIVE checked its first block.
template <LeafFn F>
int leaf_entry(gsp_t *c)
{
    Blocks blk{c};
    F(c, blk);
    return 1;
}
struct LeafReg {
    const char *label;  // checked against the symbol table: the native code is written for that address
    uint32_t addr;
    gsp_native_fn fn;
};
// Registers leaf entries (max_insns 1); false with a message if a label is elsewhere or registration fails.
bool register_leaves(const SymbolLookup &sym, std::string &error, std::initializer_list<LeafReg> leaves);


// Stack moves of the original: MOVE Rs,-*SP,1 and MOVE *SP+,Rd,1 (the latter sets N/Z, clears V).
inline void push_l(gsp_t *c, uint32_t v)
{
    c->r[GSP_SP] -= c->fs[1];
    gsp_st(c, c->r[GSP_SP], 1, v);
}
inline uint32_t pop_l(gsp_t *c)
{
    const uint32_t v = gsp_ld(c, c->r[GSP_SP], 1);
    c->r[GSP_SP] += c->fs[1];
    return mov(c, v);
}
// ABS Rd: N from the operand, Z from the result, V on 0x80000000.
inline uint32_t abs_(gsp_t *c, uint32_t t)
{
    c->n = (uint8_t)(t >> 31);
    const uint32_t r = (t >> 31) ? 0u - t : t;
    c->z = r == 0;
    c->v = t == 0x80000000u;
    return r;
}
// Signed conditions after CMP/SUB (the jump instructions of the original).
inline bool is_gt(const gsp_t *c) { return !(c->n ^ c->v) && !c->z; }
inline bool is_ge(const gsp_t *c) { return !(c->n ^ c->v); }
inline bool is_lt(const gsp_t *c) { return c->n ^ c->v; }
inline bool is_le(const gsp_t *c) { return (c->n ^ c->v) || c->z; }
inline bool is_p(const gsp_t *c) { return !c->n && !c->z; }  // JRP

// MMTM SP,... / MMFM SP,... for a list of registers, in the order the generated code uses.
inline void push_regs(gsp_t *c, std::initializer_list<int> regs)
{
    for (int r : regs) {
        c->r[GSP_SP] -= 32;
        gsp_wr(c, c->r[GSP_SP], 32, c->r[r]);
    }
}
inline void pop_regs(gsp_t *c, std::initializer_list<int> regs)
{
    for (int r : regs) {
        c->r[r] = gsp_rd(c, c->r[GSP_SP], 32);
        c->r[GSP_SP] += 32;
    }
}

// A label's address, or 0 with a message.


// ---- per-module registration (src/native/<module>.cpp) ----
bool register_collis(const SymbolLookup &sym, std::string &error);
bool register_game_loop(const SymbolLookup &sym, std::string &error);
bool register_waits(const SymbolLookup &sym, std::string &error);
bool register_watchers(const SymbolLookup &sym, std::string &error);
bool register_secret_actions(const SymbolLookup &sym, std::string &error);
bool register_rets_blocks(const SymbolLookup &sym, std::string &error);

}  // namespace wwf::native
