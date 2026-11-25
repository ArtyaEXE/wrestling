// UTIL.ASM SHAKER2's #shaker process: the screen shakes (WORLDTLY) for a10 ticks by sine * a decaying exponent; each
// tick the offset is added, the process sleeps, and the offset is taken off again. The end (flags cleared, DIE):
// the original.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t SHAKER = 0xFF812BB0u, LOOP = 0xFF812BF0u, WRAP = 0xFF812D70u, TABLE_OK = 0xFF812DA0u,
                   WAKE = 0xFF812E50u, DONE = 0xFF812F10u,
                   PRCSLP_A = 0xFF818480u;
constexpr uint32_t SINE_TABLE = 0xFF813050u, EXP_TABLE = 0xFF8130F0u, Y_ADJ = 0x0105D360u, WORLDTLY = 0x01000150u,
                   LAST_ENTRY = 9, SHK_ON = 0x0105D350u, SUCIDE_A = 0xFF8185E0u;

Probe p_sh("SHAKER2 #shaker: a tick"), p_sh_wrap("SHAKER2 #shaker: the sine table wraps");

bool shaker_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case SHAKER:
        LEAF_BLK(SHAKER, 2);
        c->r[A9] = mov(c, LAST_ENTRY);
        c->r[A11] = mov(c, c->r[A10]);
        break;
    case LOOP: break;
    case WRAP: goto wrap;
    case TABLE_OK: goto table_ok;
    case WAKE: goto wake;
    case DONE: goto done;
    default: return false;
    }
    for (;;) {
        hit(p_sh);
        LEAF_BLK(LOOP, 17);                                         // #loop
        c->r[A14] = mov(c, c->r[A9]);
        c->r[A14] = gsp_sll(c, c->r[A14], 4);
        c->r[A14] = gsp_add(c, c->r[A14], SINE_TABLE, 0);
        c->r[A0] = mov_ld(c, c->r[A14], 0);
        c->r[A1] = mov(c, c->r[A10]);
        c->r[A1] = gsp_sll(c, c->r[A1], 6);
        gsp_divu(c, A11, A1);
        c->r[A1] = gsp_sub(c, 0, c->r[A1], 0);                      // neg
        c->r[A1] = gsp_add(c, c->r[A1], 64, 0);
        c->r[A1] = gsp_sll(c, c->r[A1], 4);
        c->r[A1] = gsp_add(c, c->r[A1], EXP_TABLE, 0);
        c->r[A1] = mov_ld(c, c->r[A1], 0);
        gsp_mpys(c, A0, A1);
        c->r[A1] = gsp_sra(c, c->r[A1], 5);
        gsp_mpyu(c, A11, A1);
        gsp_st(c, Y_ADJ, 1, c->r[A1]);
        if (--c->r[A9] == 0) {                                      // dsj a9,#table_ok
            hit(p_sh_wrap);
        wrap:
            LEAF_BLK(WRAP, 1);
            c->r[A9] = mov(c, LAST_ENTRY);
        }
    table_ok:
        LEAF_BLK(TABLE_OK, 5);                                      // #table_ok
        c->r[A14] = mov_ld(c, WORLDTLY, 1);
        c->r[A1] = gsp_add(c, c->r[A1], c->r[A14], 0);
        gsp_st(c, WORLDTLY, 1, c->r[A1]);
        c->r[A0] = 1;                                               // movk: SLEEPK 1
        call_original(c, PRCSLP_A, WAKE);
        return false;
    wake:
        LEAF_BLK(WAKE, 5);
        c->r[A14] = mov_ld(c, Y_ADJ, 1);
        c->r[A1] = mov_ld(c, WORLDTLY, 1);
        c->r[A1] = gsp_sub(c, c->r[A1], c->r[A14], 0);
        gsp_st(c, WORLDTLY, 1, c->r[A1]);
        if (--c->r[A10] == 0) break;                                // dsj a10,#loop
    }
done:
    LEAF_BLK(DONE, 4);                                              // the end: flags off, SUCIDE
    c->r[A14] = 0;
    c->z = 1;
    gsp_st(c, SHK_ON, 0, c->r[A14]);
    gsp_st(c, Y_ADJ, 0, c->r[A14]);
    c->pc = SUCIDE_A;
    return false;
}

// SHAKER2 (a10 = ticks; none if 0 or negative): a shake already on is killed (KIL1C SHAKE_PID: the original's) and
// its offset taken off WORLDTLY; then SHK_ON and a new #shaker process.
constexpr uint32_t SHAKER2 = 0xFF812980u, S2_R_KIL = 0xFF812A40u, S2_NO_SHAKE = 0xFF812AE0u, S2_DONE = 0xFF812BA0u,
                   KIL1C_A = 0xFF8191E0u, SHAKE_PID = 0x13B;
Probe p_s2("SHAKER2: a shake"), p_s2_kill("SHAKER2: one on already: killed");
bool shaker2_at(gsp_t *c, Blocks &blk, bool after_kill)
{
    if (after_kill) goto r_kil;
    LEAF_BLK(SHAKER2, 2);
    c->r[A10] = mov(c, c->r[A10]);
    if (c->n) goto done;
    LEAF_BLK(0xFF8129A0u, 1);
    if (c->z) goto done;
    hit(p_s2);
    LEAF_BLK(0xFF8129B0u, 2);
    c->r[A0] = mov_ld(c, SHK_ON, 0);
    if (!c->z) {
        hit(p_s2_kill);
        LEAF_BLK(0xFF8129F0u, 2);
        c->r[A0] = mov(c, SHAKE_PID);
        call_original(c, KIL1C_A, S2_R_KIL);
        return false;
    r_kil:
        LEAF_BLK(S2_R_KIL, 4);
        c->r[A14] = mov_ld(c, Y_ADJ, 0);
        c->r[A0] = mov_ld(c, WORLDTLY, 1);
        c->r[A0] = gsp_sub(c, c->r[A0], c->r[A14], 0);
        gsp_st(c, WORLDTLY, 1, c->r[A0]);
    }
    LEAF_BLK(S2_NO_SHAKE, 5);                                       // #no_shake
    c->r[A14] = 1;                                                  // movk
    gsp_st(c, SHK_ON, 0, c->r[A14]);
    c->r[A1] = mov(c, SHAKE_PID);
    c->r[A7] = mov(c, SHAKER);
    if (!call_leaf(c, S2_DONE, getprc)) return false;
done:
    LEAF_BLK(S2_DONE, 1);
    leaf_rets(c);
    return true;
}
bool shaker2(gsp_t *c, Blocks &blk) { return shaker2_at(c, blk, false); }
bool shaker2_after_kill(gsp_t *c, Blocks &blk) { return shaker2_at(c, blk, true); }
bool shaker2_done(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(S2_DONE, 1);
    leaf_rets(c);
    return true;
}

template <uint32_t A>
bool shaker_entry(gsp_t *c, Blocks &blk)
{
    return shaker_at(c, blk, A);
}

}  // namespace

bool register_shaker(const SymbolLookup &sym, std::string &error)
{
    if (sym("WORLDTLY") != WORLDTLY || sym("PRCSLP") != PRCSLP_A) {
        error = "UTIL.ASM is not laid out as expected (SHAKER2)";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {SHAKER, leaf_entry<shaker_entry<SHAKER>>},
        {LOOP, leaf_entry<shaker_entry<LOOP>>},
        {WRAP, leaf_entry<shaker_entry<WRAP>>},
        {TABLE_OK, leaf_entry<shaker_entry<TABLE_OK>>},
        {WAKE, leaf_entry<shaker_entry<WAKE>>},
        {DONE, leaf_entry<shaker_entry<DONE>>},
        {SHAKER2, leaf_entry<shaker2>},
        {S2_R_KIL, leaf_entry<shaker2_after_kill>},
        {S2_DONE, leaf_entry<shaker2_done>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "SHAKER2 #shaker (the process, or its wake)")) {
            error = "cannot register native SHAKER2 entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native
