// Instruction accounting and block boundaries for the board display waits (HANDOFF §6.3).
// The engine also uses the instruction count and the register-load flags for diagnostics and board inputs.
#pragma once
#include "native/interface.h"
#include "game/ram_access.h"
#include <cstdint>

namespace wwf::native {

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

// MOVE to a register (from memory or a register): N and Z from the value, V cleared, C kept.
inline uint32_t mov(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}
// MOVE *addr,Rd using field size/extension `field` (0 or 1; field 1 is the game's 32-bit .L moves).
inline uint32_t mov_ld(gsp_t *c, uint32_t addr, int field) { return mov(c, game::load_field(c, addr, field)); }

// Leaf bodies: `LEAF_BLK(addr, n);` gives up (returns false) where the original would stop.
#define LEAF_BLK(addr, n)     if (!blk((addr), (n))) return false
// RETS at the end of a leaf body.
inline void leaf_rets(gsp_t *c) { c->pc = game::pop_word(c); }
// The hooked entry of a leaf: GSP_NATIVE checked its first block.
template <LeafFn F>
int leaf_entry(gsp_t *c)
{
    Blocks blk{c};
    F(c, blk);
    return 1;
}
inline bool is_lt(const gsp_t *c) { return c->n ^ c->v; }

bool register_waits(const SymbolLookup &sym, std::string &error);

}  // namespace wwf::native
