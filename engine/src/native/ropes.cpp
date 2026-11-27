// ROPES.ASM: the ring ropes. A process per rope set runs #tightloop every tick: rope_update for each of 4 ropes
// steps that rope's animation script (sequences of frames, repeated, chained by gotos) and shows the frame on the
// rope's two objects with fastanic.
//
// No stack calls here: rope_update is entered with `exgpc a10` and leaves with `jump a10`, fastanic is entered with
// `exgpc a14` (a1 holds its address) and leaves with `jump a14`. The native code runs them in place: an exchange
// with the expected routine just goes on into its native body, a jump back goes on at the return block.
#include "native/native.h"
#include "game/ropes.h"
#include "game/mproc.h"

#include <initializer_list>
#include <iterator>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t TIGHTLOOP = 0xFF97C9C0u, TIGHT_NEXT = 0xFF97C9E0u, TIGHT_END = 0xFF97CA00u,
                   MAIN_LOOP = 0xFF97C8F0u, MAIN_WAKE = 0xFF97C930u, ROPE_UPDATE = 0xFF97CA10u, FASTANIC = 0xFF97CEA0u;

Probe p_rope_tick("ropes #main_loop: a tick");
Probe p_tight_other("ropes #tightloop: a9 not rope_update");

// EXGPC Rn: Rn = return_addr, go to the old Rn. If that is `expected` the native body runs on (true); otherwise pc
// is set and the native code gives up (false).
bool exgpc(gsp_t *c, int reg, uint32_t return_addr, uint32_t expected)
{
    const uint32_t to = c->r[reg];
    c->r[reg] = return_addr;
    c->pc = to;
    return to == expected;
}

bool rope_main_at(gsp_t *c, Blocks &blk, uint32_t at);

// #tightloop of the rope process: a2 ropes from a5 (a3 bytes apart), rope_update in a9; then back to #main_loop.
bool tightloop(gsp_t *c, Blocks &blk)
{
    do {
        LEAF_BLK(TIGHTLOOP, 2);
        c->r[A10] = mov(c, c->r[A9]);
        if (!exgpc(c, A10, TIGHT_NEXT, ROPE_UPDATE)) {
            hit(p_tight_other);
            return false;
        }
        if (!game::update_rope(c)) return false;
        LEAF_BLK(TIGHT_NEXT, 2);
        c->r[A5] = gsp_add(c, c->r[A5], c->r[A3], 0);
    } while (--c->r[A2] != 0);                                      // dsjs
    LEAF_BLK(TIGHT_END, 1);                                         // jruc #main_loop
    return rope_main_at(c, blk, MAIN_LOOP);
}

// The rope process's #main_loop (SLEEPK 1) and its wake: the four ropes from #RED_OBJ, then #tightloop.
bool rope_main_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    if (at == MAIN_WAKE) {
        hit(p_rope_tick);
        LEAF_BLK(MAIN_WAKE, 5);
        c->r[A5] = mov(c, c->r[A13]);
        c->r[A5] = gsp_add(c, c->r[A5], 0x120, 0);                  // #RED_OBJ
        c->r[A1] = mov(c, FASTANIC);
        c->r[A3] = mov(c, 0xB0);                                    // PDBLKSIZ
        c->r[A2] = 4;                                               // movk
        return tightloop(c, blk);
    }
    LEAF_BLK(MAIN_LOOP, 2);
    c->r[A0] = 1;                                                   // movk: SLEEPK 1
    call_original(c, 0xFF818480u, MAIN_WAKE);                       // calla PRCSLP
    return false;
}
// new_command_wake (the rope process woken by XFERPROC): ROPE_ACTION's (priority, script) pairs for the red,
// white, blue rope and the shadow (if it has one); a pair at least as high as the rope's priority starts that
// script (count, sequence). Then #main_loop.
constexpr uint32_t NCW = 0xFF97B330u, NCW_SHADOW = 0xFF97B6E0u, NCW_END = 0xFF97B840u;
Probe p_ncw("new_command_wake"), p_ncw_set("new_command_wake: a rope's new script");
bool new_command_wake(gsp_t *c, Blocks &blk)
{
    hit(p_ncw);
    for (int k = 0; k < 4; k++) {
        const uint32_t base = 0x160 + 0xB0 * static_cast<uint32_t>(k);   // #<ROPE>_SCPTR
        uint32_t check, set;
        if (k == 0) {
            check = NCW;
            set = NCW + 0x80;
            LEAF_BLK(check, 6);
            c->r[A0] = mov_ld(c, c->r[A13] + 0x100, 1);             // ROPE_ACTION
        } else if (k < 3) {
            check = 0xFF97B480u + 0x130 * static_cast<uint32_t>(k - 1);
            set = check + 0x60;
            LEAF_BLK(check, 5);
        } else {
            LEAF_BLK(NCW_SHADOW, 2);
            c->r[A14] = mov_ld(c, c->r[A13] + 0x330, 1);            // #SHAD_OBJ
            if (c->z) break;
            check = NCW_SHADOW + 0x30;
            set = check + 0x60;
            LEAF_BLK(check, 5);
        }
        c->r[A14] = mov_ld(c, c->r[A0], 0);
        c->r[A0] += c->fs[0];
        c->r[A1] = mov_ld(c, c->r[A0], 1);
        c->r[A0] += c->fs[1];
        c->r[A2] = mov_ld(c, c->r[A13] + base + 0x60, 0);           // PRIORITY
        gsp_sub(c, c->r[A2], c->r[A14], 0);
        if (is_gt(c)) continue;
        hit(p_ncw_set);
        LEAF_BLK(set, 8);
        gsp_st(c, c->r[A13] + base + 0x60, 0, c->r[A14]);
        gsp_st(c, c->r[A13] + base, 1, c->r[A1]);                   // SCPTR
        c->r[A2] = mov_ld(c, c->r[A1], 0);
        c->r[A1] += c->fs[0];
        gsp_st(c, c->r[A13] + base + 0x20, 0, c->r[A2]);            // SCCNT
        c->r[A2] = mov_ld(c, c->r[A1], 1);
        c->r[A1] += c->fs[1];
        gsp_st(c, c->r[A13] + base + 0x30, 1, c->r[A2]);            // SQPTR
        c->r[A2] = 1;                                               // movk
        gsp_st(c, c->r[A13] + base + 0x50, 0, c->r[A2]);            // SQCNT
    }
    LEAF_BLK(NCW_END, 1);                                           // jruc #main_loop
    return rope_main_at(c, blk, MAIN_LOOP);
}

template <uint32_t A>
bool rope_main_entry(gsp_t *c, Blocks &blk)
{
    return rope_main_at(c, blk, A);
}

}  // namespace

bool register_ropes(const SymbolLookup &sym, std::string &error)
{
    game::bind_rope_animation({sym,error});
    if (!error.empty()) return false;
    if (sym("__blk1#main_loop") != MAIN_LOOP || sym("__blk1#tightloop") != TIGHTLOOP) {
        error = "ROPES.ASM is not laid out as expected (#main_loop / #tightloop)";
        return false;
    }
    return register_leaves(sym, error, {
        {"__blk1#tightloop", TIGHTLOOP, leaf_entry<tightloop>},
        {"new_command_wake", NCW, leaf_entry<new_command_wake>},
    }) && gsp_native_register(MAIN_LOOP, 1, leaf_entry<rope_main_entry<MAIN_LOOP>>, "ropes #main_loop") &&
           gsp_native_register(MAIN_WAKE, 1, leaf_entry<rope_main_entry<MAIN_WAKE>>, "ropes #main_loop: wake");
}

}  // namespace wwf::native
