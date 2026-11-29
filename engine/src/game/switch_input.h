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
}
