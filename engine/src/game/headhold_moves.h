#pragma once
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
inline void set_hold_target(gsp_t *c, uint32_t source)
{
    const auto fighter = c->r[A8];
    auto &flags = c->r[A14];
    flags = rd_word(c, fighter + eq::plyr::STATUS_FLAGS);
    set_result_flags(c, flags);
    flags |= eq::plyr::M_SMART_ATTACK;
    c->z = flags == 0;
    wr_word(c, fighter + eq::plyr::STATUS_FLAGS, flags);
    wr_long(c, fighter + eq::plyr::SMART_TARGET, rd_long(c, fighter + source));
}
bool register_headhold_moves(const SymbolLookup &sym, std::string &error);
}
