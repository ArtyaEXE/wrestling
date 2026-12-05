// DOINK.ASM: all wrestlers check the held player's three button counters for a reversal.
#include "game/holds.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
native::Probe few("bozo_check: too few presses"), trapped("bozo_check: immobilized"), reversed("bozo_check: reversal");
}

HoldReversal read_hold_reversal(gsp_t *c, uint32_t wrestler)
{
    namespace P = eq::plyr;
    const auto punch = rd_word(c, wrestler + P::SPUNCHB_COUNT);
    const auto punch_and_kick = punch + rd_word(c, wrestler + P::SKICKB_COUNT);
    HoldReversal input{punch, punch_and_kick, punch_and_kick + rd_word(c, wrestler + P::BLOCKB_COUNT), 0};
    if (input.enough_presses()) {
        input.immobilize = rd_word(c, wrestler + P::IMMOBILIZE_TIME);
        native::hit(input.immobilize ? trapped : reversed);
    } else native::hit(few);
    return input;
}

uint32_t reverse_hold(gsp_t *c, uint32_t wrestler)
{
    namespace P = eq::plyr;
    const auto flags = rd_word(c, wrestler + P::STATUS_FLAGS);
    store_field(c, wrestler + P::STATUS_FLAGS, 0, flags | P::M_SMART_ATTACK);
    const auto attacker = load_field(c, wrestler + P::WHOHITME, 1);
    store_field(c, wrestler + P::SMART_TARGET, 1, attacker);
    store_field(c, attacker + P::IMMOBILIZE_TIME, 0, 32);
    return attacker;
}
}
