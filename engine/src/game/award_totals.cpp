// AWARD.ASM: turn round counters into match awards and the player's running total.
#include "game/award_icons.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
struct {
    uint32_t rounds[2], matches[2], totals[2], comeback, streak, clock, status, rumble, roster;
} awards;

uint32_t signed_byte(gsp_t *c, uint32_t address)
{
    return gsp_sext(gsp_rd(c, address, 8), 8);
}

bool accumulate_player(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, awards.rumble);
    set_result_flags(c, r[A14]);
    if (r[A14]) return true;
    r[A0] = gsp_add(c, awards.roster, r[A0] << 5, 0);
    r[A1] = gsp_ld(c, r[A0], 1);
    set_result_flags(c, r[A1]);
    if (!r[A1]) return true;

    // A zero block counter earns two icons. Any recorded block forfeits them.
    r[A0] = r[A5] + 8 * G::BLOCKS_AWD;
    r[A1] = gsp_rd(c, r[A0], 8) ? 0 : 2;
    gsp_wr(c, r[A0], 8, r[A1]);
    for (r[A2] = G::NUM_RND_AWARDS; r[A2]; --r[A2]) {
        r[A4] = signed_byte(c, r[A5]);
        r[A3] = signed_byte(c, r[A6]) + r[A4];
        gsp_wr(c, r[A6], 8, r[A3]);
        r[A6] += 8;
        r[A5] = gsp_add(c, r[A5], 8, 0);
    }
    return true;
}

bool accumulate_round(gsp_t *c)
{
    auto &r = c->r;
    for (int reg = A0; reg <= A6; ++reg) gsp_push(c, r[reg]);
    for (unsigned side = 0; side < 2; ++side)
        call_cpp<accumulate_player>(c, {{A0, side}, {A5, awards.rounds[side]}, {A6, awards.matches[side]}});
    for (int reg = A6; reg >= A0; --reg) r[reg] = gsp_pop(c);
    return call_cpp<reset_round_awards>(c, {{A14, awards.rounds[0]}});
}

bool combine_match_awards(gsp_t *c)
{
    save_register(c, c->r[A9]);
    save_register(c, c->r[A10]);
    // Only the first player with two perfects gets a double perfect.
    for (auto table : awards.matches) {
        const auto perfect = table + G::PERFECT_AWD * 8;
        if (signed_byte(c, perfect) != 4) continue;
        gsp_wr(c, perfect, 8, 0);
        const auto twice = table + G::DBL_PERFECT_AWD * 8;
        gsp_wr(c, twice, 8, signed_byte(c, twice) + 5);
        break;
    }
    for (auto table : awards.matches) {
        const auto blocks = table + G::BLOCKS_AWD * 8;
        gsp_sub(c, signed_byte(c, blocks), 4, 0);
        if (c->n == c->v) gsp_wr(c, blocks, 8, 5);
    }
    c->r[A10] = restore_register(c);
    c->r[A9] = restore_register(c);
    return true;
}

bool total_match_icons(gsp_t *c)
{
    auto &r = c->r;
    const bool right = r[A8] != 0;
    r[A9] = awards.matches[right];
    r[A10] = awards.totals[right];
    r[A8] = gsp_ld(c, r[A10], 1);
    for (r[A11] = G::NUM_AWARDS; r[A11]; --r[A11]) {
        r[A14] = gsp_rd(c, r[A9], 8);
        r[A8] += r[A14];
        r[A9] = gsp_add(c, r[A9], 8, 0);
    }
    gsp_st(c, r[A10], 1, r[A8]);
    return true;
}

template<bool (*Add)(gsp_t *)>
void credit_wrestler(gsp_t *c, uint32_t wrestler, uint32_t award)
{
    save_register(c, c->r[A0]);
    save_register(c, c->r[A10]);
    call_cpp<Add>(c, {{A0, wrestler}, {A10, award}});
    c->r[A10] = restore_register(c);
    c->r[A0] = restore_register(c);
}

bool quick_victory(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A0, A1, A2}) gsp_push(c, r[reg]);
    const auto time = gsp_ld(c, awards.clock, 1);
    r[A0] = time & 15;
    r[A2] = time >> 16;
    r[A1] = r[A0] * 10 + r[A2];
    gsp_sub(c, r[A1], 69, 0);
    if (r[A1] > 69) credit_wrestler<add_round_icons>(c, r[A10], G::QUICK_AWD);
    for (auto reg : {A2, A1, A0}) r[reg] = gsp_pop(c);
    return true;
}

bool defeated_human(gsp_t *c)
{
    save_register(c, c->r[A9]);
    const bool right = gsp_rd(c, c->r[A10] + eq::plyr::PLYR_SIDE, 8) != 0;
    if (rd_word(c, awards.status) & (right ? 1 : 2))
        credit_wrestler<add_round_icons>(c, c->r[A10], G::DFT_HUMAN_AWD);
    c->r[A9] = restore_register(c);
    return true;
}

bool comeback_victory(gsp_t *c)
{
    save_register(c, c->r[A9]);
    const bool right = gsp_rd(c, c->r[A10] + eq::plyr::PLYR_SIDE, 8) != 0;
    if (gsp_ld(c, awards.comeback + 32 * right, 1))
        credit_wrestler<add_round_icons>(c, c->r[A10], G::COMEBACK_AWD);
    c->r[A9] = restore_register(c);
    return true;
}

bool redeem_streak(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A0, A9, A10}) gsp_push(c, r[reg]);
    r[A0] = r[A10];
    const bool right = gsp_rd(c, r[A0] + eq::plyr::PLYR_SIDE, 8) != 0;
    r[A10] = awards.streak + 32 * right;
    r[A9] = gsp_ld(c, r[A10], 1);
    set_result_flags(c, r[A9]);
    if (r[A9]) {
        credit_wrestler<add_match_icons>(c, r[A0], G::FIVE_WINS_AWD);
        c->z = 1;
        gsp_st(c, r[A10], 1, 0);
    }
    for (auto reg : {A10, A9, A0}) r[reg] = gsp_pop(c);
    return true;
}
} // namespace

bool reset_round_awards(gsp_t *c)
{
    save_register(c, c->r[A0]);
    save_register(c, c->r[A1]);
    // The countdown in the original leaves the last byte intact.
    for (unsigned i = 1; i < G::NUM_AWARDS * 2; ++i) {
        gsp_wr(c, c->r[A14], 8, 0);
        c->r[A14] = gsp_add(c, c->r[A14], 8, 0);
    }
    gsp_st(c, awards.comeback, 1, 0);
    gsp_st(c, awards.comeback + c->fs[1], 1, 0);
    c->r[A1] = restore_register(c);
    c->r[A0] = restore_register(c);
    return true;
}

bool reset_streak_awards(gsp_t *c)
{
    save_register(c, c->r[A0]);
    save_register(c, c->r[A1]);
    for (unsigned i = 1; i < G::NUM_AWARDS; ++i) {
        gsp_st(c, c->r[A14], 0, 0);
        c->r[A14] += c->fs[0];
    }
    c->r[A1] = restore_register(c);
    c->r[A0] = restore_register(c);
    return true;
}

bool clear_icon_total(gsp_t *c)
{
    const bool right = c->r[A8] != 0;
    set_result_flags(c, c->r[A8]);
    c->r[A8] = 0;
    c->z = 1;
    gsp_st(c, awards.totals[right], 1, 0);
    return true;
}

bool arm_streak_award(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A1]);
    if (!r[A1]) return true;
    for (auto reg : {A0, A1}) {
        r[A12] -= c->fs[1];
        gsp_st(c, r[A12], 1, r[reg]);
    }
    r[A2] = gsp_add(c, awards.streak, r[A2] << 5, 0);
    gsp_st(c, r[A2], 1, r[A1] % 5 == 0);
    for (auto reg : {A1, A0}) {
        r[reg] = gsp_ld(c, r[A12], 1);
        r[A12] += c->fs[1];
        set_result_flags(c, r[reg]);
    }
    return true;
}

void bind_award_totals(const Symbols &s)
{
    awards = {{s("p1rnd_award"), s("p2rnd_award")}, {s("p1mtch_award"), s("p2mtch_award")},
              {s("p1icon_total"), s("p2icon_total")}, s("pcomeback"), s("pwsarm"), s("match_time"),
              s("PSTATUS"), s("royal_rumble"), s("process_ptrs")};
}

bool register_award_totals(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_award_icons(s);
    bind_award_totals(s);
    struct Entry { const char *name; gsp_native_fn run; };
    const Entry entries[] = {
        {"rst_awards", [](gsp_t *c) { reset_round_awards(c); return returns(c); }},
        {"rst_winstreak_awards", [](gsp_t *c) { reset_streak_awards(c); return returns(c); }},
        {"accumulate_awards", [](gsp_t *c) { accumulate_round(c); return returns(c); }},
        {"adjust_perfects", [](gsp_t *c) { combine_match_awards(c); return returns(c); }},
        {"total_icons", [](gsp_t *c) { total_match_icons(c); return returns(c); }},
        {"clear_icon_total", [](gsp_t *c) { clear_icon_total(c); return returns(c); }},
        {"is_it_a_really_quick_win", [](gsp_t *c) { quick_victory(c); return returns(c); }},
        {"give_award_if_opponent_is_human", [](gsp_t *c) { defeated_human(c); return returns(c); }},
        {"check_for_award_for_big_comeback", [](gsp_t *c) { comeback_victory(c); return returns(c); }},
        {"arm_winstreak_award", [](gsp_t *c) { arm_streak_award(c); return returns(c); }},
        {"check_for_award_for_winstreak", [](gsp_t *c) { redeem_streak(c); return returns(c); }},
    };
    for (const auto &entry : entries) {
        const auto address = s(entry.name);
        if (!error.empty()) return false;
        if (!gsp_native_register(address, 1, entry.run, entry.name)) {
            error = std::string("cannot register ") + entry.name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
