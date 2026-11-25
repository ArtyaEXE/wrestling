// LIFEBAR.ASM: the meters process's tick (`meters` from #main_loop):
//  - inc_life for every wrestler (the shown life PLT_CLIFE moves 2 pixels a tick toward PLT_LIFE), only on the match
//    screen (WHICH_SCREEN = DUMRETS);
//  - update_meter for both meters: the bar's hidden part (OFSET), blinking for one outside the ring alone;
//  - a drone side's name blinks with INSERT COIN / PRESS START (CR_STRTP, civanic: the original's, with native
//    continuations at their returns; the P2 half keeps the original's slips: it sets P1CNTR and its jrhs goes to
//    the P1 half's #enough_money);
//  - SLEEPK 1 (PRCSLP; the process wakes at the continuation after it).
#include "native/native.h"

#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t INC_LIFE = 0xFF992BC0u, UPDATE_METER = 0xFF98FB20u, MAIN_LOOP = 0xFF98B320u,
                   MAINT_LOOP = 0xFF98B330u, JUST_DISPLAY = 0xFF98B400u, PRCSLP_A = 0xFF818480u,
                   CR_STRTP = 0xFF9051F0u, CIVANIC = 0xFF8148D0u;
// continuations (returns of calls into the original)
constexpr uint32_t R_STRTP1 = 0xFF98B6E0u, R_CIV1 = 0xFF98B750u, P2 = 0xFF98B930u, R_STRTP2 = 0xFF98BBD0u,
                   R_CIV2 = 0xFF98BC40u, OK = 0xFF98BE20u, R_SLEEP = 0xFF98BE60u;
constexpr uint32_t LIFE_DATA = 0x011635E0u, METER_DATA = 0x011637A0u, WHICH_SCREEN = 0x011640F0u,
                   DUMRETS = 0xFF9A6BF0u, PSTATUS = 0x010F2260u, NUM_OPPS = 0x011B46E0u, PROCESS_PTRS = 0x010F2A60u,
                   NAME_TBL = 0xFF98F880u, ROLLING_COUNT = 0x0105C440u, WF_START = 0xFFDBED20u,
                   WF_INSERT = 0xFFDBEC90u;
constexpr uint32_t PLT_CLIFE = 0x10, MD_LINK = 0, MD_LIFE = 0x10, MD_NAME = 0x50, MD_SIZE = 0x90, OFSET = 0x100,
                   OFLAGS = 0xE0, M_NODISP = 0x80, LIFE_MAX = 0xA3, OUTSIDE_ALONE = 0xB70, WRESTLERNUM = 0x590,
                   P1CNTR = 0x100, P2CNTR = 0x110, P1STATE = 0x120, P2STATE = 0x130, TSEC = 0x35, NUM_WRES = 7;

Probe p_inc_grow("inc_life: grows"), p_inc_shrink("inc_life: shrinks"), p_inc_snap("inc_life: overshot: set");
Probe p_um_full("update_meter: full bar: shown"), p_um_alone("update_meter: outside alone: blinks"),
    p_um_hide("update_meter: hidden (drone, not the match screen)"), p_um_show("update_meter: shown");
Probe p_m_tick("meters: tick"), p_m_noinc("meters: not the match screen"), p_m_p1("meters: P1 a drone: blink"),
    p_m_p1_msg("meters: P1: coin message"), p_m_p1_name("meters: P1: the name"), p_m_p2("meters: P2 a drone: blink"),
    p_m_p2_msg("meters: P2: coin message"), p_m_p2_name("meters: P2: the name");

// a0 = PLYRNUM.
bool inc_life(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(INC_LIFE, 7);
    c->r[A1] = mov(c, c->r[A0]);
    c->r[A1] = gsp_sll(c, c->r[A1], 6);
    c->r[A1] = gsp_add(c, c->r[A1], LIFE_DATA, 0);
    c->r[A2] = mov_ld(c, c->r[A1], 0);                              // PLT_LIFE
    c->r[A3] = mov_ld(c, c->r[A1] + PLT_CLIFE, 0);
    gsp_sub(c, c->r[A3], c->r[A2], 0);
    if (!c->z) {
        LEAF_BLK(0xFF992C70u, 1);
        if (!is_gt(c)) {
            hit(p_inc_grow);
            LEAF_BLK(0xFF992C80u, 3);
            c->r[A3] = gsp_add(c, c->r[A3], 2, 0);
            gsp_sub(c, c->r[A2], c->r[A3], 0);
        } else {
            hit(p_inc_shrink);
            LEAF_BLK(0xFF992CC0u, 2);                               // #shrink
            c->r[A3] = gsp_sub(c, c->r[A3], 2, 0);
            gsp_sub(c, c->r[A3], c->r[A2], 0);
        }
        LEAF_BLK(0xFF992CF0u, 1);                                   // #set
        if (!is_ge(c)) {
            hit(p_inc_snap);
            LEAF_BLK(0xFF992D00u, 1);
            c->r[A3] = mov(c, c->r[A2]);
        }
        LEAF_BLK(0xFF992D10u, 1);                                   // #inrange
        gsp_st(c, c->r[A1] + PLT_CLIFE, 0, c->r[A3]);
    }
    LEAF_BLK(0xFF992D30u, 1);                                       // #done
    leaf_rets(c);
    return true;
}

// a0 = meter (0 / 1).
bool update_meter(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(UPDATE_METER, 13);
    c->r[A1] = mov(c, MD_SIZE);
    gsp_mpyu(c, A0, A1);
    c->r[A1] = gsp_add(c, c->r[A1], METER_DATA, 0);
    c->r[A2] = mov_ld(c, c->r[A1] + MD_LINK, 0);
    c->r[A3] = mov(c, c->r[A2]);
    c->r[A3] = gsp_sll(c, c->r[A3], 6);
    c->r[A3] = gsp_add(c, c->r[A3], LIFE_DATA, 0);
    c->r[A8] = mov_ld(c, c->r[A1] + MD_LIFE, 1);
    c->r[A14] = mov_ld(c, c->r[A3] + PLT_CLIFE, 0);
    c->r[A14] = gsp_sub(c, 0, c->r[A14], 0);                        // neg
    c->r[A14] = gsp_add(c, c->r[A14], LIFE_MAX, 0);                 // pixels to hide
    gsp_st(c, c->r[A8] + OFSET, 0, c->r[A14]);
    if (c->z) {
        hit(p_um_full);
        goto not_to_worry;
    }
    LEAF_BLK(0xFF98FC90u, 2);
    gsp_sub(c, c->r[A2], 2, 0);
    if (!is_ge(c)) {
        LEAF_BLK(0xFF98FCC0u, 6);
        c->r[A6] = mov(c, c->r[A2]);
        c->r[A6] = gsp_sll(c, c->r[A6], 5);
        c->r[A6] = gsp_add(c, c->r[A6], PROCESS_PTRS, 0);
        c->r[A6] = mov_ld(c, c->r[A6], 1);
        c->r[A1] = mov_ld(c, c->r[A6] + OUTSIDE_ALONE, 0);
        if (!c->z) {
            hit(p_um_alone);
            LEAF_BLK(0xFF98FD50u, 3);
            c->r[A0] = mov_ld(c, ROLLING_COUNT, 0);
            c->r[A0] = gsp_sll(c, c->r[A0], 31);
            if (c->z) {
                LEAF_BLK(0xFF98FDA0u, 3);
                c->r[A1] = mov_ld(c, c->r[A8] + OFLAGS, 0);
                c->r[A1] ^= M_NODISP;
                c->z = c->r[A1] == 0;
                gsp_st(c, c->r[A8] + OFLAGS, 0, c->r[A1]);
            }
            LEAF_BLK(0xFF98FE10u, 1);                               // ignore_it
            leaf_rets(c);
            return true;
        }
    }
    LEAF_BLK(0xFF98FE20u, 3);                                       // we_are_a_drone_ignore
    c->r[A1] = mov_ld(c, WHICH_SCREEN, 1);
    gsp_sub(c, c->r[A1], DUMRETS, 0);
    if (!c->z) {
        hit(p_um_hide);
        LEAF_BLK(0xFF98FE90u, 4);
        c->r[A1] = mov_ld(c, c->r[A8] + OFLAGS, 0);
        c->r[A1] |= M_NODISP;
        c->z = c->r[A1] == 0;
        gsp_st(c, c->r[A8] + OFLAGS, 0, c->r[A1]);
        leaf_rets(c);
        return true;
    }
not_to_worry:
    hit(p_um_show);
    LEAF_BLK(0xFF98FF10u, 4);                                       // #NOT_TO_WORRY
    c->r[A1] = mov_ld(c, c->r[A8] + OFLAGS, 0);
    c->r[A1] &= 0xFFFF & ~M_NODISP;
    c->z = c->r[A1] == 0;
    gsp_st(c, c->r[A8] + OFLAGS, 0, c->r[A1]);
    leaf_rets(c);
    return true;
}

// `meters` from #main_loop / #maint_loop / JUST_DISPLAY_THEM or a continuation.
bool meters_at(gsp_t *c, Blocks &blk, uint32_t at)
{
    switch (at) {
    case MAIN_LOOP: break;
    case MAINT_LOOP: goto maint_loop;
    case JUST_DISPLAY: goto just_display;
    case R_STRTP1: goto r_strtp1;
    case R_CIV1:
        LEAF_BLK(R_CIV1, 1);                                        // jruc #p2
        goto p2;
    case P2: goto p2;
    case R_STRTP2: goto r_strtp2;
    case R_CIV2:
        LEAF_BLK(R_CIV2, 1);                                        // jruc #ok
        goto ok;
    case OK: goto ok;
    case R_SLEEP:
        LEAF_BLK(R_SLEEP, 1);                                       // jruc #main_loop
        break;
    default: return false;
    }
    hit(p_m_tick);
    LEAF_BLK(MAIN_LOOP, 1);
    c->r[A0] = 0;
    c->z = 1;
maint_loop:
    for (;;) {
        LEAF_BLK(MAINT_LOOP, 3);
        c->r[A1] = mov_ld(c, WHICH_SCREEN, 1);
        gsp_sub(c, c->r[A1], DUMRETS, 0);
        if (!c->z) {
            hit(p_m_noinc);
            break;
        }
        LEAF_BLK(0xFF98B3A0u, 1);
        if (!call_leaf(c, 0xFF98B3C0u, inc_life)) return false;
        LEAF_BLK(0xFF98B3C0u, 3);
        c->r[A0] = gsp_add(c, c->r[A0], 1, 0);
        gsp_sub(c, c->r[A0], NUM_WRES, 0);
        if (c->z) break;
    }
just_display:
    LEAF_BLK(JUST_DISPLAY, 2);                                      // JUST_DISPLAY_THEM
    c->r[A0] = 0;
    c->z = 1;
    if (!call_leaf(c, 0xFF98B430u, update_meter)) return false;
    LEAF_BLK(0xFF98B430u, 2);
    c->r[A0] = 1;                                                   // movk
    if (!call_leaf(c, 0xFF98B460u, update_meter)) return false;
    LEAF_BLK(0xFF98B460u, 4);
    c->r[A1] = mov(c, METER_DATA);
    c->r[A0] = mov_ld(c, PSTATUS, 0);
    c->z = !(c->r[A0] & 1);
    if (!c->z) goto p2;
    LEAF_BLK(0xFF98B4E0u, 4);                                       // P1 a drone
    c->r[A0] = mov_ld(c, c->r[A13] + P1CNTR, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    gsp_st(c, c->r[A13] + P1CNTR, 0, c->r[A0]);
    if (!c->z) goto p2;
    hit(p_m_p1);
    LEAF_BLK(0xFF98B540u, 4);
    c->r[A0] = mov_ld(c, c->r[A13] + P1STATE, 0);
    c->r[A0] ^= 1;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A13] + P1STATE, 0, c->r[A0]);
    if (c->z) {
        hit(p_m_p1_name);
        LEAF_BLK(0xFF98B760u, 4);                                   // #doname
        c->r[A0] = mov(c, TSEC * 4);
        c->r[A14] = mov_ld(c, NUM_OPPS, 0);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        if (c->z) {
            LEAF_BLK(0xFF98B7D0u, 1);
            c->r[A0] = gsp_sra(c, c->r[A0], 1);
        }
        LEAF_BLK(0xFF98B7E0u, 11);                                  // #tset1b
        gsp_st(c, c->r[A13] + P1CNTR, 0, c->r[A0]);
        c->r[A0] = mov_ld(c, c->r[A1] + MD_LINK, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], PROCESS_PTRS, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A0] = mov_ld(c, c->r[A0] + WRESTLERNUM, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], NAME_TBL, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A8] = mov_ld(c, c->r[A1] + MD_NAME, 1);
        call_original(c, CIVANIC, P2);                              // calla civanic (returns to #p2)
        return false;
    }
    hit(p_m_p1_msg);
    LEAF_BLK(0xFF98B5C0u, 4);
    c->r[A0] = mov(c, TSEC);
    c->r[A14] = mov_ld(c, NUM_OPPS, 0);
    c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
    if (c->z) {
        LEAF_BLK(0xFF98B630u, 1);
        c->r[A0] = gsp_sla(c, c->r[A0], 1);
    }
    LEAF_BLK(0xFF98B640u, 4);                                       // #tset1a
    gsp_st(c, c->r[A13] + P1CNTR, 0, c->r[A0]);
    c->r[A8] = mov_ld(c, c->r[A1] + MD_NAME, 1);
    c->r[A0] = mov(c, WF_START);
    call_original(c, CR_STRTP, R_STRTP1);                           // calla CR_STRTP
    return false;
r_strtp1:
    LEAF_BLK(R_STRTP1, 1);
    if (c->c) {                                                     // jrhs #enough_money
        LEAF_BLK(0xFF98B6F0u, 1);
        c->r[A0] = mov(c, WF_INSERT);
    }
enough_money:
    LEAF_BLK(0xFF98B720u, 1);                                       // #enough_money
    call_original(c, CIVANIC, R_CIV1);                              // calla civanic
    return false;
p2:
    LEAF_BLK(P2, 5);                                                // #p2
    c->r[A1] = mov(c, METER_DATA);
    c->r[A1] = gsp_add(c, c->r[A1], MD_SIZE, 0);
    c->r[A0] = mov_ld(c, PSTATUS, 0);
    c->z = !((c->r[A0] >> 1) & 1);
    if (!c->z) goto ok;
    LEAF_BLK(0xFF98B9D0u, 4);                                       // P2 a drone
    c->r[A0] = mov_ld(c, c->r[A13] + P2CNTR, 0);
    c->r[A0] = gsp_sub(c, c->r[A0], 1, 0);
    gsp_st(c, c->r[A13] + P2CNTR, 0, c->r[A0]);
    if (!c->z) goto ok;
    hit(p_m_p2);
    LEAF_BLK(0xFF98BA30u, 4);
    c->r[A0] = mov_ld(c, c->r[A13] + P2STATE, 0);
    c->r[A0] ^= 1;
    c->z = c->r[A0] == 0;
    gsp_st(c, c->r[A13] + P2STATE, 0, c->r[A0]);
    if (c->z) {
        hit(p_m_p2_name);
        LEAF_BLK(0xFF98BC50u, 4);                                   // #doname2
        c->r[A0] = mov(c, TSEC * 4);
        c->r[A14] = mov_ld(c, NUM_OPPS, 0);
        c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
        if (c->z) {
            LEAF_BLK(0xFF98BCC0u, 1);
            c->r[A0] = gsp_sra(c, c->r[A0], 1);
        }
        LEAF_BLK(0xFF98BCD0u, 11);                                  // #tset2b (P1CNTR: as the original)
        gsp_st(c, c->r[A13] + P1CNTR, 0, c->r[A0]);
        c->r[A0] = mov_ld(c, c->r[A1] + MD_LINK, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], PROCESS_PTRS, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A0] = mov_ld(c, c->r[A0] + WRESTLERNUM, 0);
        c->r[A0] = gsp_sll(c, c->r[A0], 5);
        c->r[A0] = gsp_add(c, c->r[A0], NAME_TBL, 0);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        c->r[A8] = mov_ld(c, c->r[A1] + MD_NAME, 1);
        call_original(c, CIVANIC, OK);                              // calla civanic (returns to #ok)
        return false;
    }
    hit(p_m_p2_msg);
    LEAF_BLK(0xFF98BAB0u, 4);
    c->r[A0] = mov(c, TSEC);
    c->r[A14] = mov_ld(c, NUM_OPPS, 0);
    c->r[A14] = gsp_sub(c, c->r[A14], 1, 0);
    if (c->z) {
        LEAF_BLK(0xFF98BB20u, 1);
        c->r[A0] = gsp_sla(c, c->r[A0], 1);
    }
    LEAF_BLK(0xFF98BB30u, 4);                                       // #tsetsa (P1CNTR: as the original)
    gsp_st(c, c->r[A13] + P1CNTR, 0, c->r[A0]);
    c->r[A8] = mov_ld(c, c->r[A1] + MD_NAME, 1);
    c->r[A0] = mov(c, WF_START);
    call_original(c, CR_STRTP, R_STRTP2);
    return false;
r_strtp2:
    LEAF_BLK(R_STRTP2, 1);
    if (!c->c) goto enough_money;                                   // jrhs #enough_money (the P1 half's)
    LEAF_BLK(0xFF98BBE0u, 1);
    c->r[A0] = mov(c, WF_INSERT);
    LEAF_BLK(0xFF98BC10u, 1);                                       // #enough_money2
    call_original(c, CIVANIC, R_CIV2);
    return false;
ok:
    LEAF_BLK(OK, 2);                                                // #ok: SLEEPK 1
    c->r[A0] = 1;                                                   // movk
    call_original(c, PRCSLP_A, R_SLEEP);
    return false;
}

template <uint32_t A>
bool meters_entry(gsp_t *c, Blocks &blk)
{
    return meters_at(c, blk, A);
}

}  // namespace

bool register_meters(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> syms[] = {
        {"inc_life", INC_LIFE}, {"update_meter", UPDATE_METER}, {"JUST_DISPLAY_THEM", JUST_DISPLAY},
        {"PRCSLP", PRCSLP_A}, {"CR_STRTP", CR_STRTP}, {"civanic", CIVANIC}, {"life_data", LIFE_DATA},
        {"meter_data", METER_DATA}, {"WHICH_SCREEN", WHICH_SCREEN}, {"DUMRETS", DUMRETS}, {"PSTATUS", PSTATUS},
        {"NUM_OPPS", NUM_OPPS}, {"process_ptrs", PROCESS_PTRS},
        {"ROLLING_COUNT", ROLLING_COUNT}, {"__blk211#main_loop", MAIN_LOOP}, {"__blk211#maint_loop", MAINT_LOOP},
        {"__blk211#p2", P2}, {"__blk211#ok", OK}};
    for (const auto &[name, addr] : syms)
        if (need(sym, name, error) != addr) {
            if (error.empty()) error = std::string("LIFEBAR.ASM (meters) is not laid out as expected: ") + name;
            return false;
        }
    if (!register_leaves(sym, error, {{"inc_life", INC_LIFE, leaf_entry<inc_life>},
                                      {"update_meter", UPDATE_METER, leaf_entry<update_meter>},
                                      {"JUST_DISPLAY_THEM", JUST_DISPLAY, leaf_entry<meters_entry<JUST_DISPLAY>>}}))
        return false;
    const std::pair<uint32_t, gsp_native_fn> conts[] = {
        {MAIN_LOOP, leaf_entry<meters_entry<MAIN_LOOP>>},   {MAINT_LOOP, leaf_entry<meters_entry<MAINT_LOOP>>},
        {R_STRTP1, leaf_entry<meters_entry<R_STRTP1>>},     {R_CIV1, leaf_entry<meters_entry<R_CIV1>>},
        {P2, leaf_entry<meters_entry<P2>>},                 {R_STRTP2, leaf_entry<meters_entry<R_STRTP2>>},
        {R_CIV2, leaf_entry<meters_entry<R_CIV2>>},         {OK, leaf_entry<meters_entry<OK>>},
        {R_SLEEP, leaf_entry<meters_entry<R_SLEEP>>},
    };
    for (const auto &[addr, fn] : conts)
        if (!gsp_native_register(addr, 1, fn, "meters (the loop, or a return into it)")) {
            error = "cannot register native meters entries";
            return false;
        }
    return true;
}

}  // namespace wwf::native
