#pragma once
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
// WAITSWITCH_DWN reads fresh buttons and opponent-relative stick edges from A8.
// The shift sets carry; the stick load then supplies N and clears overflow.
inline uint32_t new_wrestler_switches(gsp_t *c)
{
    const auto buttons = gsp_sll(c, rd_word(c, c->r[A8] + eq::plyr::BUT_VAL_DOWN), 4);
    c->r[A1] = rd_word(c, c->r[A8] + eq::plyr::STICK_REL_NEW);
    set_result_flags(c, c->r[A1]);
    return buttons | c->r[A1];
}

enum class SwitchEdge { expired, pending, waiting, wrong, matched };

// A11 survives process sleeps. The deadline and an already queued move take
// precedence over a fresh edge, including on the final tick of the window.
inline SwitchEdge read_switch_edge(gsp_t *c, uint32_t expected, uint32_t ignored)
{
    auto &r = c->r;
    r[A11] = gsp_sub(c, r[A11], 1, 0);
    if (!r[A11]) return SwitchEdge::expired;
    r[A0] = rd_long(c, r[A8] + eq::plyr::SPECIAL_MOVE_ADDR);
    set_result_flags(c, r[A0]);
    if (r[A0]) return SwitchEdge::pending;
    r[A0] = new_wrestler_switches(c) & ~ignored;
    c->z = r[A0] == 0;
    if (!r[A0]) return SwitchEdge::waiting;
    return gsp_sub(c, r[A0], expected, 0) ? SwitchEdge::wrong : SwitchEdge::matched;
}
}
