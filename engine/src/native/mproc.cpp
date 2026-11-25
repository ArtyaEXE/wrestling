// MPROC.ASM: the process scheduler's sleep and dispatch (the multitasker).
//  - PRCSLP (a process sleeps a0 ticks; its wake address is the return address on the stack) / PRCLSP (the same,
//    wake address in a7): save the wake address, a8-a11 and the process stack pointer (a12) in the process, and the
//    sleep time;
//  - prcd1: the next process on the active list counts its sleep down; the first one due is resumed (its saved
//    registers, `jump a7`: control goes to it); the end of the list returns to process_dispatch's caller.
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCSLP = 0xFF818480u, PRCLSP = 0xFF818490u, PRCD1 = 0xFF8184F0u, PRCDX = 0xFF8185D0u;
constexpr uint32_t PDATA = 0x100, PTIME = 0x30, PREGS = 0x40;

Probe p_sl("PRCSLP: a process sleeps"), p_d_wait("prcd1: a process still asleep"),
    p_d_wake("prcd1: a process wakes (jump a7)"), p_d_end("prcd1: end of the list");

// From prcd1: the next process due. Every block is an entry of its own (the original stops at any of them when the
// frame's time runs out; prcd1_at goes on from there).
constexpr uint32_t D_COUNT = 0xFF818510u, D_WAKE = 0xFF818570u, D_GO = 0xFF8185C0u;
bool prcd1_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case PRCD1: break;
    case D_COUNT: goto count;
    case D_WAKE: goto wake;
    case D_GO: goto go;
    case PRCDX: goto x;
    default: return false;
    }
    for (;;) {
        LEAF_BLK(PRCD1, 2);
        c->r[A13] = mov_ld(c, c->r[A13], 1);
        if (c->z) break;
    count:
        LEAF_BLK(D_COUNT, 4);
        c->r[A0] = mov_ld(c, c->r[A13] + PTIME, 0);
        c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
        gsp_st(c, c->r[A13] + PTIME, 0, c->r[A0]);
        if (is_gt(c)) {
            hit(p_d_wait);
            continue;
        }
        hit(p_d_wake);
    wake:
        LEAF_BLK(D_WAKE, 3);
        c->r[A1] = mov(c, c->r[A13]);
        c->r[A1] = gsp_add(c, c->r[A1], PREGS, 0);
        for (int r : {A12, A11, A10, A9, A8, A7}) {                 // mmfm a1,a7,a8,a9,a10,a11,a12
            c->r[r] = gsp_rd(c, c->r[A1], 32);
            c->r[A1] += 32;
        }
    go:
        LEAF_BLK(D_GO, 1);                                          // #go
        c->pc = c->r[A7];                                           // jump a7: the process
        return false;
    }
    hit(p_d_end);
x:
    LEAF_BLK(PRCDX, 1);                                             // prcdx
    leaf_rets(c);
    return true;
}
bool prcd1(gsp_t *c, Blocks &blk) { return prcd1_at(c, blk, PRCD1); }
template <uint32_t A>
bool prcd1_entry(gsp_t *c, Blocks &blk) { return prcd1_at(c, blk, A); }

// PRCLSP: a7 = wake address, a0 = ticks.
bool prclsp(gsp_t *c, Blocks &blk)
{
    hit(p_sl);
    LEAF_BLK(PRCLSP, 4);
    c->r[A1] = mov(c, c->r[A13]);
    c->r[A1] = gsp_add(c, c->r[A1], PDATA, 0);
    for (int r : {A7, A8, A9, A10, A11, A12}) {                     // mmtm a1,a7,a8,a9,a10,a11,a12
        c->r[A1] -= 32;
        gsp_wr(c, c->r[A1], 32, c->r[r]);
    }
    c->r[A1] -= c->fs[0];                                           // move a0,-*a1: the sleep time
    gsp_st(c, c->r[A1], 0, c->r[A0]);
    return prcd1(c, blk);
}

// PRCSLP: the wake address is the return address on the stack.
bool prcslp(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(PRCSLP, 1);
    c->r[A7] = pop_l(c);
    return prclsp(c, blk);
}


// ---- AUDIT.ASM L_TIMER (process_dispatch each tick): in attract, the octopus page switch combination (its GETPRC:
// the original); then the play timer counts down by dirqtimer, at 0 the audit process (GETPRC: the original).
namespace lt {
constexpr uint32_t L_TIMER = 0xFF903D40u, OCTO_GO = 0xFF903F30u, NO_CK_OCTO = 0xFF903FE0u, AUDIT_GO = 0xFF904090u;
constexpr uint32_t GAMSTATE_A = 0x010F27E0u, SWITCH_ADDR = 0x010F2150u, OCT_FLG = 0x01162AC0u,
                   DIRQTIMER_A = 0x0105C250u, PLAYTIMER = 0x011629E0u;
Probe p_lt("L_TIMER"), p_lt_amode("L_TIMER: attract: octopus check"), p_lt_octo("L_TIMER: octopus page (the original)"),
    p_lt_audit("L_TIMER: audit time (the original)");
}  // namespace lt

bool l_timer(gsp_t *c, Blocks &blk)
{
    using namespace lt;
    hit(p_lt);
    LEAF_BLK(L_TIMER, 3);
    c->r[A0] = mov_ld(c, GAMSTATE_A, 0);
    gsp_sub(c, c->r[A0], 1, 0);                                     // INAMODE
    if (c->z) {
        hit(p_lt_amode);
        LEAF_BLK(0xFF903DA0u, 6);
        c->r[A0] = mov_ld(c, SWITCH_ADDR, 1);
        c->r[A0] = in_word(c, kInSwitch, c->r[A0]);
        c->r[A0] = ~c->r[A0];
        c->z = c->r[A0] == 0;
        c->r[A0] &= 0x7F7F;
        c->z = c->r[A0] == 0;
        c->r[A1] = mov_ld(c, OCT_FLG, 0);
        bool go = true;
        if (!is_gt(c)) {
            LEAF_BLK(0xFF903E60u, 2);
            gsp_sub(c, c->r[A0], 0x7171, 0);
            if (!c->z) {
                go = false;
            } else {
                LEAF_BLK(0xFF903E90u, 1);
                c->r[A1] = mov(c, 0x35);                            // TSEC
            }
        }
        if (go) {
            LEAF_BLK(0xFF903EB0u, 3);                               // #p2
            c->r[A1] = gsp_sub(c, c->r[A1], 1, 0);
            gsp_st(c, OCT_FLG, 0, c->r[A1]);
            if (!is_gt(c)) {
                LEAF_BLK(0xFF903F00u, 2);
                gsp_sub(c, c->r[A0], 0x202, 0);
                if (c->z) {
                    hit(p_lt_octo);
                    continue_original(c, OCTO_GO);
                    return false;
                }
            }
        }
    }
    LEAF_BLK(NO_CK_OCTO, 5);                                        // #NO_CK_OCTO
    c->r[A1] = mov_ld(c, DIRQTIMER_A, 0);
    c->r[A0] = mov_ld(c, PLAYTIMER, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], c->r[A1], 0);
    gsp_st(c, PLAYTIMER, 0, c->r[A0]);
    if (!is_gt(c)) {
        hit(p_lt_audit);
        continue_original(c, AUDIT_GO);
        return false;
    }
    LEAF_BLK(0xFF904130u, 2);                                       // #not5
    gsp_st(c, PLAYTIMER, 0, c->r[A0]);
    leaf_rets(c);
    return true;
}

// ---- process_dispatch: the object list's z/y sort, the wait for the display interrupt, L_TIMER, then prcd1 --------
// The display interrupt can come at any block of the sort and of the wait (RETI returns there): every block is an
// entry of its own.
namespace pd {
constexpr uint32_t ENTRY = 0xFF818180u, LP = 0xFF8181F0u, YZ0 = 0xFF818260u, YZ0_LT = 0xFF8182C0u,
                   YZ0_Y = 0xFF8182D0u, PRISWAP = 0xFF8182F0u, PRIOK = 0xFF818380u, YZLP = 0xFF8183C0u,
                   AGAIN = 0xFF8183E0u, LP2 = 0xFF818400u, TIMER = 0xFF818440u, AFTER_TIMER = 0xFF818470u;
constexpr uint32_t ACTIVE = 0x01000000u, OBJLST = 0x01000060u, DIRQTIMER = 0x0105C250u, L_TIMER = 0xFF903D40u;
constexpr uint32_t OZPOS = 0xD0, OYPOS = 0xB0;
Probe p_pd("process_dispatch"), p_pd_swap("process_dispatch: sort: swap"), p_pd_again("process_dispatch: sort again"),
    p_pd_wait("process_dispatch: waiting for the display interrupt");
}  // namespace pd

bool process_dispatch_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace pd;
    switch (at) {
    case ENTRY: break;
    case LP: goto lp;
    case YZ0: goto yz0;
    case YZ0_LT: goto yz0_lt;
    case YZ0_Y: goto yz0_y;
    case PRISWAP: goto priswap;
    case PRIOK: goto priok;
    case YZLP: goto yzlp;
    case AGAIN: goto again;
    case LP2: goto lp2;
    case AFTER_TIMER: goto after_timer;
    default: return false;
    }
    hit(p_pd);
    LEAF_BLK(ENTRY, 3);
    c->r[A13] = mov(c, ACTIVE);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, DIRQTIMER, 0, c->r[A0]);                              // tell DIRQ to flip and draw
lp:
    LEAF_BLK(LP, 5);                                                // #lp: the sort pass (inlined obj_yzsort)
    c->r[A0] = mov(c, OBJLST);
    c->r[A1] = 1;                                                   // movk
    c->r[A1] = gsp_sll(c, c->r[A1], 31);                            // lowest z
    c->r[A8] = 0;
    c->z = 1;
    goto yzlp;                                                      // jruc yzlp
yz0:
    LEAF_BLK(YZ0, 4);
    c->r[A6] = mov_ld(c, c->r[A2] + OZPOS, 0);
    c->r[A7] = mov_ld(c, c->r[A2] + OYPOS, 0);
    gsp_sub(c, c->r[A6], c->r[A1], 0);
    if (is_gt(c)) goto priok;                                       // next z > current z
yz0_lt:
    LEAF_BLK(YZ0_LT, 1);
    if (is_lt(c)) goto priswap;
yz0_y:
    LEAF_BLK(YZ0_Y, 2);
    gsp_sub(c, c->r[A7], c->r[A5], 0);
    if (is_ge(c)) goto priok;                                       // next y >= current y
priswap:
    hit(p_pd_swap);
    LEAF_BLK(PRISWAP, 9);                                           // the current after the next
    c->st_rest &= ~GSP_ST_IE;                                       // dint
    c->r[A8] = 1;                                                   // movk
    gsp_st(c, c->r[A4], 1, c->r[A2]);
    gsp_st(c, c->r[A0], 1, gsp_ld(c, c->r[A2], 1));
    gsp_st(c, c->r[A2], 1, c->r[A0]);
    c->r[A8] = 1;
    c->st_rest |= GSP_ST_IE;                                        // eint
    c->r[A4] = mov(c, c->r[A2]);
    goto yzlp;
priok:
    LEAF_BLK(PRIOK, 4);
    c->r[A4] = mov(c, c->r[A0]);
    c->r[A0] = mov(c, c->r[A2]);
    c->r[A1] = mov(c, c->r[A6]);
    c->r[A5] = mov(c, c->r[A7]);
yzlp:
    LEAF_BLK(YZLP, 2);
    c->r[A2] = mov_ld(c, c->r[A0], 1);
    if (!c->z) goto yz0;
again:
    LEAF_BLK(AGAIN, 2);
    c->r[A8] = mov(c, c->r[A8]);
    if (!c->z) {
        hit(p_pd_again);
        goto lp;
    }
lp2:
    for (;;) {                                                      // #lp2: wait for DIRQ
        LEAF_BLK(LP2, 2);
        c->r[A0] = mov_ld(c, DIRQTIMER, 0);
        if (!c->z) break;
        hit(p_pd_wait);
    }
    LEAF_BLK(TIMER, 1);
    if (!call_leaf(c, AFTER_TIMER, l_timer)) return false;          // calla L_TIMER
after_timer:
    LEAF_BLK(AFTER_TIMER, 1);                                       // jruc prcd1
    return prcd1(c, blk);
}

template <uint32_t A>
bool process_dispatch_entry(gsp_t *c, Blocks &blk)
{
    return process_dispatch_at(c, blk, A);
}


// SUCIDE: the running process (a13) off the active list onto its free list (FREE, or SFREE for the special ones at
// SPRCSTR and up), then prcd1 from the one before it. Not on the list (sucerr: ERRORLOG): the original.
constexpr uint32_t SUCIDE = 0xFF8185E0u, SUCERR = 0xFF8187D0u, FREE_A = 0x01000020u, SFREE_A = 0x01000040u,
                   SPRCSTR_A = 0x010E7140u;
Probe p_suc("SUCIDE: a process dies"), p_suc_s("SUCIDE: a special process"), p_suc_err("SUCIDE: not found (the original)");
bool sucide(gsp_t *c, Blocks &blk)
{
    hit(p_suc);
    LEAF_BLK(SUCIDE, 1);
    c->r[A1] = mov(c, pd::ACTIVE);
    for (;;) {
        LEAF_BLK(0xFF818610u, 3);                                   // suclp
        c->r[A2] = mov(c, c->r[A1]);
        c->r[A1] = mov_ld(c, c->r[A1], 1);
        if (c->z) {
            hit(p_suc_err);
            continue_original(c, SUCERR);
            return false;
        }
        LEAF_BLK(0xFF818640u, 2);
        gsp_sub(c, c->r[A13], c->r[A1], 0);
        if (c->z) break;
    }
    LEAF_BLK(0xFF818660u, 3);
    gsp_st(c, c->r[A2], 1, gsp_ld(c, c->r[A1], 1));                // unlink
    gsp_sub(c, c->r[A1], SPRCSTR_A, 0);
    uint32_t list = FREE_A;
    if (is_ge(c)) {
        hit(p_suc_s);
        LEAF_BLK(0xFF818740u, 5);                                   // #suclink_sproc
        list = SFREE_A;
    } else {
        LEAF_BLK(0xFF8186B0u, 5);
    }
    gsp_st(c, c->r[A1], 1, gsp_ld(c, list, 1));
    c->r[A1] += c->fs[1];
    c->r[A1] = gsp_sub(c, c->r[A1], 32, 0);
    gsp_st(c, list, 1, c->r[A1]);
    c->r[A13] = mov(c, c->r[A2]);
    return prcd1(c, blk);                                           // jruc prcd1
}


// WRESTLE.ASM mainlp: the main loop. process_dispatch (all processes for a tick), then - a13 is 0 there, else the
// original's ERRORLOG - RAND stirred with HCOUNT and sp, switch_unstack (an empty switch queue: natively; a switch to
// start a process for: the original), snd_update, PCNT + 1.
namespace ml {
constexpr uint32_t MAINLP = 0xFF81D060u, R_PD = 0xFF81D090u, ML_ERR = 0xFF81D0B0u, MAINPOK = 0xFF81D160u,
                   R_UNSTACK = 0xFF81D240u, R_SND = 0xFF81D270u, UNSTACK = 0xFF81D2F0u, UNSTACK_MORE = 0xFF81D360u,
                   UNSTACK_X = 0xFF81D500u, SND_UPDATE = 0xFF8AD7C0u;
constexpr uint32_t RAND_A = 0x0105C450u, HCOUNT_A = 0xC00001C0u, PCNT_A = 0x010F22A0u, SWSTACK_P = 0x010F22C0u,
                   SWSTACKTOP = 0x010F26E0u;
Probe p_ml("mainlp: a tick"), p_ml_sw("mainlp: a switch queued (the original)"), p_ml_err("mainlp: a13 left set (the original)");
}  // namespace ml

bool mainlp_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace ml;
    switch (at) {
    case MAINLP: break;
    case R_PD: goto r_pd;
    case MAINPOK: goto mainpok;
    case R_UNSTACK: goto r_unstack;
    case R_SND: goto r_snd;
    default: return false;
    }
loop:
    hit(p_ml);
    LEAF_BLK(MAINLP, 1);
    call_original(c, pd::ENTRY, R_PD);                              // calla process_dispatch
    return false;
r_pd:
    LEAF_BLK(R_PD, 2);
    c->r[A13] = mov(c, c->r[A13]);
    if (!c->z) {
        hit(p_ml_err);
        continue_original(c, ML_ERR);
        return false;
    }
mainpok:
    LEAF_BLK(MAINPOK, 7);
    c->r[A1] = mov_ld(c, RAND_A, 1);
    c->r[A1] = gsp_rl(c, c->r[A1], c->r[A1] & 31);
    c->r[A14] = in_word(c, kInHcount, HCOUNT_A);
    c->r[A1] = gsp_rl(c, c->r[A1], c->r[A14] & 31);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[GSP_SP], 0);
    gsp_st(c, RAND_A, 1, c->r[A1]);
    gsp_push(c, R_UNSTACK);                                         // callr switch_unstack
    LEAF_BLK(UNSTACK, 3);
    c->r[A3] = mov_ld(c, SWSTACK_P, 1);
    gsp_sub(c, c->r[A3], SWSTACKTOP, 0);
    if (!c->z) {
        hit(p_ml_sw);
        continue_original(c, UNSTACK_MORE);
        return false;
    }
    LEAF_BLK(UNSTACK_X, 1);
    leaf_rets(c);
r_unstack:
    LEAF_BLK(R_UNSTACK, 1);
    call_original(c, SND_UPDATE, R_SND);                            // calla snd_update
    return false;
r_snd:
    LEAF_BLK(R_SND, 4);
    c->r[A0] = mov_ld(c, PCNT_A, 1);
    c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
    gsp_st(c, PCNT_A, 1, c->r[A0]);
    goto loop;
}
template <uint32_t A>
bool mainlp_entry(gsp_t *c, Blocks &blk)
{
    return mainlp_at(c, blk, A);
}

}  // namespace

bool register_mproc(const SymbolLookup &sym, std::string &error)
{
    if (sym("PRCSLP") != PRCSLP || sym("PRCLSP") != PRCLSP || sym("prcd1") != PRCD1 || sym("prcdx") != PRCDX) {
        error = "MPROC.ASM is not laid out as expected (PRCSLP / prcd1)";
        return false;
    }
    // (yz0 / priswap / priok / yzlp exist twice: DISPLAY.ASM obj_yzsort has the same labels; checked by address.)
    if (sym("process_dispatch") != pd::ENTRY || sym("L_TIMER") != pd::L_TIMER ||
        sym("dirqtimer") != pd::DIRQTIMER || sym("OBJLST") != pd::OBJLST || sym("ACTIVE") != pd::ACTIVE) {
        error = "MPROC.ASM is not laid out as expected (process_dispatch)";
        return false;
    }
    if (!register_leaves(sym, error, {{"PRCSLP", PRCSLP, leaf_entry<prcslp>},
                                      {"PRCLSP", PRCLSP, leaf_entry<prclsp>},
                                      {"prcd1", PRCD1, leaf_entry<prcd1>},
                                      {"prcdx", PRCDX, leaf_entry<prcd1_entry<PRCDX>>},
                                      {"SUCIDE", SUCIDE, leaf_entry<sucide>},
                                      {"L_TIMER", lt::L_TIMER, leaf_entry<l_timer>},
                                      {"mainlp", ml::MAINLP, leaf_entry<mainlp_entry<ml::MAINLP>>},
                                      {"process_dispatch", pd::ENTRY, leaf_entry<process_dispatch_entry<pd::ENTRY>>}}))
        return false;
    for (const auto &[addr, fn] : {std::pair<uint32_t, gsp_native_fn>{D_COUNT, leaf_entry<prcd1_entry<D_COUNT>>},
                                   {D_WAKE, leaf_entry<prcd1_entry<D_WAKE>>}, {D_GO, leaf_entry<prcd1_entry<D_GO>>}})
        if (!gsp_native_register(addr, 1, fn, "prcd1 (a block: the frame's time ran out there)")) {
            error = "cannot register native prcd1 blocks";
            return false;
        }
    if (sym("mainpok") != ml::MAINPOK || sym("switch_unstack") != ml::UNSTACK || sym("RAND") != ml::RAND_A ||
        sym("swstack_p") != ml::SWSTACK_P || sym("snd_update") != ml::SND_UPDATE) {
        error = "WRESTLE.ASM is not laid out as expected (mainlp)";
        return false;
    }
    if (!gsp_native_register(ml::R_PD, 1, leaf_entry<mainlp_entry<ml::R_PD>>, "mainlp@after process_dispatch") ||
        !gsp_native_register(ml::MAINPOK, 1, leaf_entry<mainlp_entry<ml::MAINPOK>>, "mainlp@mainpok") ||
        !gsp_native_register(ml::R_UNSTACK, 1, leaf_entry<mainlp_entry<ml::R_UNSTACK>>, "mainlp@after switch_unstack") ||
        !gsp_native_register(ml::R_SND, 1, leaf_entry<mainlp_entry<ml::R_SND>>, "mainlp@after snd_update")) {
        error = "cannot register native mainlp entries";
        return false;
    }
    const std::pair<uint32_t, gsp_native_fn> blocks[] = {
        {pd::LP, leaf_entry<process_dispatch_entry<pd::LP>>},
        {pd::YZ0, leaf_entry<process_dispatch_entry<pd::YZ0>>},
        {pd::YZ0_LT, leaf_entry<process_dispatch_entry<pd::YZ0_LT>>},
        {pd::YZ0_Y, leaf_entry<process_dispatch_entry<pd::YZ0_Y>>},
        {pd::PRISWAP, leaf_entry<process_dispatch_entry<pd::PRISWAP>>},
        {pd::PRIOK, leaf_entry<process_dispatch_entry<pd::PRIOK>>},
        {pd::YZLP, leaf_entry<process_dispatch_entry<pd::YZLP>>},
        {pd::AGAIN, leaf_entry<process_dispatch_entry<pd::AGAIN>>},
        {pd::LP2, leaf_entry<process_dispatch_entry<pd::LP2>>},
        {pd::AFTER_TIMER, leaf_entry<process_dispatch_entry<pd::AFTER_TIMER>>},
    };
    for (const auto &[addr, fn] : blocks)
        if (!gsp_native_register(addr, 1, fn, "process_dispatch (a block: back from an interrupt)")) {
            error = "cannot register native process_dispatch blocks";
            return false;
        }
    return true;
}

}  // namespace wwf::native
