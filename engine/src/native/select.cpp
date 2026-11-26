#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t PRCSLP_A = 0xFF818480u;

constexpr uint32_t GET_START_DOWN = 0xff813dd0u;

// UTIL.ASM FLASHME (a8 = object, a9 = color): unless it is flashing already, 2 ticks drawn in the constant color
// (OCONST, M_CONNON), then back to normal (M_WRNONZ); SUCIDE.
namespace fm {
constexpr uint32_t START = 0xFF80DED0u, WAKE = 0xFF80DFB0u, X = 0xFF80E030u;
}
Probe p_fm("FLASHME");
bool flashme_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace fm;
    if (at == WAKE) goto wake;
    if (at == X) goto x;
    hit(p_fm);
    LEAF_BLK(START, 2);
    c->r[A0] = mov_ld(c, c->r[A8] + 0x160, 0);                      // OCONST
    if (!c->z) goto x;
    LEAF_BLK(0xFF80DF00u, 7);
    gsp_st(c, c->r[A8] + 0x160, 0, c->r[A9]);
    c->fs[0] = 4;
    c->fe[0] = 0;
    c->r[A0] = 8;                                                   // movk M_CONNON
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A0]);
    c->fs[0] = 16;
    c->fe[0] = 1;
    c->r[A0] = 2;                                                   // SLEEPK 2
    call_original(c, PRCSLP_A, WAKE);
    return false;
wake:
    LEAF_BLK(WAKE, 6);
    c->r[A0] = 0;
    c->z = 1;
    gsp_st(c, c->r[A8] + 0x160, 0, c->r[A0]);
    c->fs[0] = 4;
    c->fe[0] = 0;
    c->r[A0] = 2;                                                   // movk M_WRNONZ
    gsp_st(c, c->r[A8] + 0xF0, 0, c->r[A0]);
    c->fs[0] = 16;
    c->fe[0] = 1;
x:
    LEAF_BLK(X, 1);
    c->pc = 0xFF8185E0u;                                            // SUCIDE
    return false;
}
template <uint32_t A>
bool flashme_entry(gsp_t *c, Blocks &blk) { return flashme_at(c, blk, A); }

// SELECT.ASM __blk373 #loop (a player's join / continue countdown; a10 ticks a second, a11 the seconds, a6 the
// credits seen, a7: start counts): each tick SLEEPK 1 (a6, a7 kept on the a12 stack); the player in (PSTATUS) ->
// #buyin; the credits changed -> #coin_loop_reset; start of either player (when a7) -> #start_hit; a button newly
// pressed -> #new_button_press, held -> #old_button_press; a second gone -> #sec_elapsed. Those are the original's;
// GET_CREDITS too (its return is an entry). Every block is an entry.
namespace cl373 {
constexpr uint32_t LOOP = 0xFF9779C0u, R_SLP = 0xFF977A20u, CRED = 0xFF977AB0u, R_CRED = 0xFF977AE0u, A7_CHK = 0xFF977B00u,
                   S1 = 0xFF977B20u, R_S1 = 0xFF977B70u, S2 = 0xFF977B90u, R_S2 = 0xFF977C10u, SKIP = 0xFF977C30u,
                   R_BD = 0xFF977C80u, BC = 0xFF977CA0u, R_BC = 0xFF977CF0u, DSJ = 0xFF977D10u,
                   BUYIN = 0xFF977F20u, COIN_RESET = 0xFF977680u, START_HIT = 0xFF977EF0u, NEW_BTN = 0xFF977EA0u,
                   OLD_BTN = 0xFF977EC0u, SEC = 0xFF977D30u, GET_CREDITS = 0xFF9062B0u, PLAYER = 0x110;
constexpr uint32_t ALL[] = {LOOP, R_SLP, CRED, R_CRED, A7_CHK, S1, R_S1, S2, R_S2, SKIP, R_BD, BC, R_BC, DSJ};
}
Probe p_cl373("select: join countdown: a tick"), p_cl373_out("select: join countdown: an input, credits or a second");
bool join_countdown_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    using namespace cl373;
    auto out = [c](uint32_t block) {
        hit(p_cl373_out);
        continue_original(c, block);
        return false;
    };
    switch (at) {
    case LOOP: goto loop;
    case R_SLP: goto r_slp;
    case CRED: goto cred;
    case R_CRED: goto r_cred;
    case A7_CHK: goto a7;
    case S1: goto s1;
    case R_S1: goto r_s1;
    case S2: goto s2;
    case R_S2: goto r_s2;
    case SKIP: goto skip;
    case R_BD: goto r_bd;
    case BC: goto bc;
    case R_BC: goto r_bc;
    case DSJ: goto dsj;
    default: return false;
    }
    for (;;) {
    loop:
        LEAF_BLK(LOOP, 4);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A6]);
        c->r[A12] -= c->fs[1];
        gsp_st(c, c->r[A12], 1, c->r[A7]);
        c->r[A0] = 1;                                               // movk 1,a0: SLEEPK 1
        call_original(c, PRCSLP_A, R_SLP);
        return false;
    r_slp:
        hit(p_cl373);
        LEAF_BLK(R_SLP, 6);
        c->r[A7] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A6] = mov_ld(c, c->r[A12], 1);
        c->r[A12] += c->fs[1];
        c->r[A14] = mov_ld(c, 0x010F2260u, 0);                      // PSTATUS
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        c->z = !((c->r[A14] >> (c->r[A0] & 31)) & 1);               // btst a0,a14
        if (!c->z) return out(BUYIN);
    cred:
        LEAF_BLK(CRED, 1);
        call_original(c, GET_CREDITS, R_CRED);
        return false;
    r_cred:
        LEAF_BLK(R_CRED, 2);
        gsp_sub(c, c->r[A6], c->r[A0], 0);                          // cmp a0,a6
        if (!c->z) return out(COIN_RESET);
    a7:
        LEAF_BLK(A7_CHK, 2);
        c->r[A7] = mov(c, c->r[A7]);
        if (c->z) goto skip;
    s1:
        LEAF_BLK(S1, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        call_original(c, GET_START_DOWN, R_S1);
        return false;
    r_s1:
        LEAF_BLK(R_S1, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(START_HIT);
    s2:
        LEAF_BLK(S2, 3);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        c->r[A0] ^= 1;                                              // xori 1,a0: the other player
        c->z = c->r[A0] == 0;
        call_original(c, GET_START_DOWN, R_S2);
        return false;
    r_s2:
        LEAF_BLK(R_S2, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(START_HIT);
    skip:
        LEAF_BLK(SKIP, 2);                                          // #skip_start_check
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        if (!call_leaf(c, R_BD, get_but_val_down)) return false;
    r_bd:
        LEAF_BLK(R_BD, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(NEW_BTN);
    bc:
        LEAF_BLK(BC, 2);
        c->r[A0] = mov_ld(c, c->r[A13] + PLAYER, 0);
        if (!call_leaf(c, R_BC, get_but_val_cur)) return false;
    r_bc:
        LEAF_BLK(R_BC, 2);
        c->r[A0] = mov(c, c->r[A0]);
        if (!c->z) return out(OLD_BTN);
    dsj:
        LEAF_BLK(DSJ, 1);
        if (--c->r[A10] == 0) return out(SEC);                      // dsj a10,#loop
    }
}
template <uint32_t A>
bool join_countdown_entry(gsp_t *c, Blocks &blk) { return join_countdown_at(c, blk, A); }

}  // namespace

bool register_select(const SymbolLookup &sym, std::string &error)
{
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {fm::START, leaf_entry<flashme_entry<fm::START>>},
        {fm::WAKE, leaf_entry<flashme_entry<fm::WAKE>>},
        {fm::X, leaf_entry<flashme_entry<fm::X>>},
    };
    for (const auto &[addr, fn] : entries)
        if (!gsp_native_register(addr, 1, fn, "SELECT.ASM player selection")) {
            error = "cannot register player selection";
            return false;
        }
    if (sym("get_start_down") != GET_START_DOWN || sym("__blk370#loop") != cl373::LOOP ||
        sym("__blk370#skip_start_check") != cl373::SKIP || sym("GET_CREDITS") != cl373::GET_CREDITS) {
        error = "SELECT.ASM's join countdown is not laid out as expected";
        return false;
    }
    using namespace cl373;
    const std::pair<uint32_t, gsp_native_fn> cl_entries[] = {
        {LOOP, leaf_entry<join_countdown_entry<LOOP>>}, {R_SLP, leaf_entry<join_countdown_entry<R_SLP>>},
        {CRED, leaf_entry<join_countdown_entry<CRED>>}, {R_CRED, leaf_entry<join_countdown_entry<R_CRED>>},
        {A7_CHK, leaf_entry<join_countdown_entry<A7_CHK>>},     {S1, leaf_entry<join_countdown_entry<S1>>},
        {R_S1, leaf_entry<join_countdown_entry<R_S1>>}, {S2, leaf_entry<join_countdown_entry<S2>>},
        {R_S2, leaf_entry<join_countdown_entry<R_S2>>}, {SKIP, leaf_entry<join_countdown_entry<SKIP>>},
        {R_BD, leaf_entry<join_countdown_entry<R_BD>>}, {BC, leaf_entry<join_countdown_entry<BC>>},
        {R_BC, leaf_entry<join_countdown_entry<R_BC>>}, {DSJ, leaf_entry<join_countdown_entry<DSJ>>},
    };
    for (const auto &[addr, fn] : cl_entries)
        if (!gsp_native_register(addr, 1, fn, "select: join countdown (__blk373 #loop)")) {
            error = "cannot register native join countdown";
            return false;
        }
    return true;
}

}  // namespace wwf::native
