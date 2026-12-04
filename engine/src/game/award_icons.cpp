// AWARD.ASM accumulates each human player's round and match awards in byte counters.
#include "game/award_icons.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t icons, rounds[2], matches[2]; } scores;
native::Probe player("award icons: human"), drone("award icons: drone"), right("award icons: right side"),
    match("award icons: match table"), round("award icons: round table");

void add_icons(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope)
{
    auto &r = c->r;
    const auto a8 = saved_register_value(c, r[A8]);
    const auto a9 = saved_register_value(c, r[A9]);
    const auto &tables = scope == AwardScope::round ? scores.rounds : scores.matches;
    native::hit(scope == AwardScope::round ? round : match);
    const auto number = rd_word(c, wrestler + eq::plyr::PLYRNUM);
    gsp_sub(c, number, 2, 0);
    if (static_cast<int32_t>(number) < 2) {
        native::hit(player);
        const auto offset = award * 8;
        const bool second = gsp_rd(c, wrestler + eq::plyr::PLYR_SIDE, 8) != 0;
        if (second) native::hit(right);
        const auto address = r[A10] = tables[second] + offset;
        const auto increment = gsp_sext(gsp_rd(c, scores.icons + offset, 8), 8);
        const auto previous = gsp_sext(gsp_rd(c, address, 8), 8);
        gsp_wr(c, address, 8, gsp_add(c, previous, increment, 0));
    } else native::hit(drone);
    r[A8] = a8;
    set_result_flags(c, r[A9] = a9);
}
}

bool add_round_icons(gsp_t *c) { add_icons(c, c->r[A0], c->r[A10], AwardScope::round); return true; }
bool add_match_icons(gsp_t *c) { add_icons(c, c->r[A0], c->r[A10], AwardScope::match); return true; }

bool credit_wrestler(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope)
{
    const auto a0 = saved_register_value(c, c->r[A0]);
    const auto a10 = saved_register_value(c, c->r[A10]);
    add_icons(c, wrestler, award, scope);
    c->r[A10] = a10;
    set_result_flags(c, c->r[A0] = a0);
    return true;
}

void bind_award_icons(const Symbols &s)
{
    scores = {s("award_icons"), {s("p1rnd_award"),s("p2rnd_award")}, {s("p1mtch_award"),s("p2mtch_award")}};
}

bool register_award_icons(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_award_icons(s);
    const auto round_entry = s("round_award"), match_entry = s("match_award");
    if (!error.empty()) return false;
    if (!gsp_native_register(round_entry,1,[](gsp_t *c){ add_round_icons(c); return returns(c); },"round_award") ||
        !gsp_native_register(match_entry,1,[](gsp_t *c){ add_match_icons(c); return returns(c); },"match_award")) {
        error = "cannot register award icons";
        return false;
    }
    return true;
}
}
