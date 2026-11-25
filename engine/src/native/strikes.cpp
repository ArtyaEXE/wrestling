// What is left of the old native code of the wrestlers' button handlers (the handlers, their JJXM chains and moves are
// C++ now: src/game/strikes.cpp): AWARD.ASM round_award.
#include "native/native.h"

#include <string>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };
constexpr uint32_t PLYRNUM = 0x580, PLYR_SIDE = 0x5B0;
constexpr uint32_t ROUND_AWARD = 0xFF890D30u;
uint32_t p1rnd_award, p2rnd_award, award_icons;

Probe p_ra_player("round_award: a player"), p_ra_side2("round_award: player 2 side");


}  // namespace

// AWARD.ASM round_award: a0 = wrestler, a10 = award -> a player (not a drone) gets the award's icon count added to
// his side's round awards. Registers kept.
bool round_award(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(ROUND_AWARD, 5);
    push_l(c, c->r[A9]);
    push_l(c, c->r[A8]);
    c->r[A9] = mov_ld(c, c->r[A0] + PLYRNUM, 0);
    gsp_sub(c, c->r[A9], 2, 0);
    if (!is_ge(c)) {
        hit(p_ra_player);
        LEAF_BLK(0xFF890DA0u, 4);
        c->r[A10] = gsp_sll(c, c->r[A10], 3);
        c->r[A8] = mov(c, c->r[A10]);
        c->r[A9] = mov(c, gsp_sext(gsp_rd(c, c->r[A0] + PLYR_SIDE, 8), 8));
        if (c->z) {
            LEAF_BLK(0xFF890E30u, 1);
            c->r[A10] = gsp_add(c, c->r[A10], p1rnd_award, 0);
        } else {
            hit(p_ra_side2);
            LEAF_BLK(0xFF890DF0u, 2);
            c->r[A10] = gsp_add(c, c->r[A10], p2rnd_award, 0);
        }
        LEAF_BLK(0xFF890E60u, 5);                                   // #cks_rnd_go
        c->r[A8] = gsp_add(c, c->r[A8], award_icons, 0);
        c->r[A8] = mov(c, gsp_sext(gsp_rd(c, c->r[A8], 8), 8));
        c->r[A9] = mov(c, gsp_sext(gsp_rd(c, c->r[A10], 8), 8));
        c->r[A9] = gsp_add(c, c->r[A9], c->r[A8], 0);
        gsp_wr(c, c->r[A10], 8, c->r[A9]);
    }
    LEAF_BLK(0xFF890ED0u, 3);                                       // #ra_out
    c->r[A8] = pop_l(c);
    c->r[A9] = pop_l(c);
    leaf_rets(c);
    return true;
}

bool register_strikes(const SymbolLookup &sym, std::string &error)
{
    p1rnd_award = need(sym, "p1rnd_award", error);
    p2rnd_award = need(sym, "p2rnd_award", error);
    award_icons = need(sym, "award_icons", error);
    if (!error.empty()) return false;
    return register_leaves(sym, error, {{"round_award", ROUND_AWARD, leaf_entry<round_award>}});
}

}  // namespace wwf::native
