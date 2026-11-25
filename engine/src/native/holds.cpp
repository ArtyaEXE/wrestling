// DOINK.ASM bozo_check (one copy, all the wrestler modules call it): carry set if the held one hammered super buttons
// and block (>= 18 presses) and is not immobilized - then the reversal (smart target, immobilize the holder,
// FIND_AND_KILL_ENDLESS). The wrestlers' mode handlers themselves are C++ now (src/game/strikes.cpp).
#include "native/native.h"

#include <string>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };

constexpr uint32_t BLOCKB_COUNT = 0x810, SPUNCHB_COUNT = 0x820, SKICKB_COUNT = 0x840, IMMOBILIZE_TIME = 0xAE0,
                   WHOHITME = 0x4E0, STATUS_FLAGS = 0xB50, SMART_TARGET = 0xCA0, M_SMART_ATTACK = 0x10,
                   BOZO_PRESSES = 18;
constexpr uint32_t BOZO_CHECK = 0xFFA34F10u, BOZO_AFTER_KILL = 0xFFA35110u, FIND_AND_KILL_ENDLESS = 0xFF8B6A00u;

Probe p_bz_no("bozo_check: too few presses"), p_bz_immob("bozo_check: immobilized"),
    p_bz_yes("bozo_check: reversal");

}  // namespace

bool bozo_check(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BOZO_CHECK, 7);
    c->r[A0] = mov_ld(c, c->r[A13] + SPUNCHB_COUNT, 0);
    c->r[A1] = mov_ld(c, c->r[A13] + SKICKB_COUNT, 0);
    c->r[A2] = mov_ld(c, c->r[A13] + BLOCKB_COUNT, 0);
    c->r[A1] = gsp_add(c, c->r[A1], c->r[A0], 0);
    c->r[A2] = gsp_add(c, c->r[A2], c->r[A1], 0);
    gsp_sub(c, c->r[A2], BOZO_PRESSES, 0);
    if (is_lt(c)) {
        hit(p_bz_no);
        goto no_bozo;
    }
    LEAF_BLK(0xFFA34FC0u, 2);
    c->r[A14] = mov_ld(c, c->r[A13] + IMMOBILIZE_TIME, 0);
    if (!c->z) {
        hit(p_bz_immob);
        goto no_bozo;
    }
    hit(p_bz_yes);
    LEAF_BLK(0xFFA34FF0u, 8);                                       // SMRTTGT a13,WHOHITME; immobilize him
    c->r[A14] = mov_ld(c, c->r[A13] + STATUS_FLAGS, 0);
    c->r[A14] |= M_SMART_ATTACK;
    c->z = c->r[A14] == 0;
    gsp_st(c, c->r[A13] + STATUS_FLAGS, 0, c->r[A14]);
    gsp_st(c, c->r[A13] + SMART_TARGET, 1, gsp_ld(c, c->r[A13] + WHOHITME, 1));
    c->r[A0] = mov_ld(c, c->r[A13] + WHOHITME, 1);
    c->r[A14] = 32;                                                 // movk
    gsp_st(c, c->r[A0] + IMMOBILIZE_TIME, 0, c->r[A14]);
    call_original(c, FIND_AND_KILL_ENDLESS, BOZO_AFTER_KILL);       // -> bozo_after_kill
    return false;
no_bozo:
    LEAF_BLK(0xFFA35130u, 2);
    c->c = 0;
    leaf_rets(c);
    return true;
}

namespace {

// bozo_check after FIND_AND_KILL_ENDLESS: carry set (a reversal).
bool bozo_after_kill(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(BOZO_AFTER_KILL, 2);
    c->c = 1;
    leaf_rets(c);
    return true;
}

}  // namespace

bool register_holds(const SymbolLookup &sym, std::string &error)
{
    if (sym("bozo_check") != BOZO_CHECK) {
        error = "bozo_check is not where holds.cpp expects it";
        return false;
    }
    if (sym("FIND_AND_KILL_ENDLESS") != FIND_AND_KILL_ENDLESS) {
        error = "FIND_AND_KILL_ENDLESS moved";
        return false;
    }
    if (!register_leaves(sym, error, {{"bozo_check", BOZO_CHECK, leaf_entry<bozo_check>}})) return false;
    if (!register_unless_taken(BOZO_AFTER_KILL, 1, leaf_entry<bozo_after_kill>, "bozo_check@after FIND_AND_KILL_ENDLESS")) {
        error = "cannot register native bozo_check@after FIND_AND_KILL_ENDLESS";
        return false;
    }
    return true;
}

}  // namespace wwf::native
