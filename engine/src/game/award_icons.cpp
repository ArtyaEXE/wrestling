// AWARD.ASM accumulates each human player's round and match awards in byte counters.
#include "game/award_icons.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct { uint32_t icons, rounds[2], matches[2]; } scores;
native::Probe player("award icons: human"), drone("award icons: drone"), right("award icons: right side"),
    match("award icons: match table"), round("award icons: round table");

bool add_icons(gsp_t *c, const uint32_t (&tables)[2])
{
    auto &r = c->r;
    save_register(c,r[A9]); save_register(c,r[A8]);
    r[A9] = rd_word(c,r[A0] + eq::plyr::PLYRNUM);
    gsp_sub(c,r[A9],2,0);
    if (c->n ^ c->v) {
        native::hit(player);
        const auto offset = r[A10] * 8;
        const bool second = gsp_rd(c,r[A0] + eq::plyr::PLYR_SIDE,8) != 0;
        if (second) native::hit(right);
        r[A10] = gsp_add(c,offset,tables[second],0);
        r[A8] = gsp_sext(gsp_rd(c,scores.icons+offset,8),8);
        r[A9] = gsp_sext(gsp_rd(c,r[A10],8),8);
        r[A9] = gsp_add(c,r[A9],r[A8],0);
        gsp_wr(c,r[A10],8,r[A9]);
    } else native::hit(drone);
    r[A8] = restore_register(c); r[A9] = restore_register(c);
    return true;
}
}

bool add_round_icons(gsp_t *c) { native::hit(round); return add_icons(c,scores.rounds); }
bool add_match_icons(gsp_t *c) { native::hit(match); return add_icons(c,scores.matches); }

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
