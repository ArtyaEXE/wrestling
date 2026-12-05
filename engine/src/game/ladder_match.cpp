// PROGRESS.ASM distinguishes the last ladder match from its world-title eight-on-one variant.
#include "game/ladder_match.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
uint32_t belt, current, last;
native::Probe final_battle("is_final_match: last ladder slot"), intercontinental("is_8_on_1: intercontinental belt");
}

void bind_ladder_match(const Symbols &s)
{
    belt = s("belt_type");
    current = s("CURRENT_LADDER");
    last = s("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32;
}

LadderPosition read_ladder_position(gsp_t *c)
{
    return {read_raw(c, belt, 16), rd_long(c, current), last};
}

bool final_ladder_match(LadderPosition position)
{
    const bool final = position.current == position.last;
    if (final) native::hit(final_battle);
    return final;
}

bool eight_on_one(LadderPosition position)
{
    if (position.belt) return final_ladder_match(position);
    native::hit(intercontinental);
    return false;
}
}
