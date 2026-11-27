#pragma once
#include "game/game.h"
#include "xlat/eq.h"

namespace cabinet_fixture {
inline void adjustment(gsp_t *c, unsigned number, uint32_t value)
{
    const auto address = wwf::eq::link::ADJUSTORG + number * wwf::eq::link::ADJ_SIZE;
    for (unsigned i = 0; i < 4; ++i)
        gsp_wr(c, address + i * wwf::eq::link::C_BYTE_SIZE, 8, value >> (24 - 8*i));
}
}
