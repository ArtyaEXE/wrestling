// AWARD.ASM accumulates each human player's round and match awards in byte counters.
#include "game/fighter_motion.h"
#include "game/award_icons.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t icons, rounds[2], matches[2]; } scores;
native::Probe player("award icons: human"), drone("award icons: drone"), right("award icons: right side"),
    match("award icons: match table"), round("award icons: round table");

int signed_byte(gsp_t *c, uint32_t address)
{
    return static_cast<int>(read_raw(c, address, 8) ^ 128) - 128;
}
}

std::optional<AwardCounter> read_award_counter(gsp_t *c, uint32_t number, uint32_t wrestler, uint32_t award,
                                               AwardScope scope)
{
    native::hit(scope == AwardScope::round ? round : match);
    if (static_cast<int32_t>(number) >= 2) {
        native::hit(drone);
        return {};
    }
    native::hit(player);
    const auto &tables = scope == AwardScope::round ? scores.rounds : scores.matches;
    const bool second = read_raw(c, wrestler + eq::plyr::PLYR_SIDE, 8) != 0;
    if (second) native::hit(right);
    const auto offset = award * 8;
    const auto address = tables[second] + offset;
    const auto increment = signed_byte(c, scores.icons + offset);
    return AwardCounter{address, signed_byte(c, address), increment};
}

void grant_award(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope)
{
    const auto number = fighter_word(c, wrestler, FighterWord::roster_slot);
    const auto counter = read_award_counter(c, number, wrestler, award, scope);
    if (counter) write_raw(c, counter->address, 8, static_cast<uint8_t>(counter->previous + counter->increment));
}

void bind_award_icons(const Symbols &s)
{
    scores = {s("award_icons"), {s("p1rnd_award"),s("p2rnd_award")}, {s("p1mtch_award"),s("p2mtch_award")}};
}

}
