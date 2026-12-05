// AWARD.ASM: turn round counters into match awards and the player's running total.
#include "game/award_icons.h"
#include "xlat/eq.h"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
struct {
    uint32_t rounds[2], matches[2], totals[2], comeback, streak, clock, status, rumble, roster;
} awards;

uint32_t signed_byte(gsp_t *c, uint32_t address)
{
    return gsp_sext(read_raw(c, address, 8), 8);
}

bool accumulate_player(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = rd_word(c, awards.rumble);
    set_result_flags(c, r[A14]);
    if (r[A14]) return true;
    r[A0] = gsp_add(c, awards.roster, r[A0] << 5, 0);
    r[A1] = load_wrestler_at_slot(c, r[A0]);
    set_result_flags(c, r[A1]);
    if (!r[A1]) return true;

    // A zero block counter earns two icons. Any recorded block forfeits them.
    r[A0] = r[A5] + 8 * G::BLOCKS_AWD;
    r[A1] = read_raw(c, r[A0], 8) ? 0 : 2;
    write_raw(c, r[A0], 8, r[A1]);
    for (r[A2] = G::NUM_RND_AWARDS; r[A2]; --r[A2]) {
        r[A4] = signed_byte(c, r[A5]);
        r[A3] = signed_byte(c, r[A6]) + r[A4];
        write_raw(c, r[A6], 8, r[A3]);
        r[A6] += 8;
        r[A5] = gsp_add(c, r[A5], 8, 0);
    }
    return true;
}

} // namespace

bool accumulate_round(gsp_t *c)
{
    auto &r = c->r;
    const std::array saved{r[A0], r[A1], r[A2], r[A3], r[A4], r[A5], r[A6]};
    for (unsigned side = 0; side < 2; ++side) {
        r[A0] = side;
        r[A5] = awards.rounds[side];
        r[A6] = awards.matches[side];
        accumulate_player(c);
    }
    for (unsigned i = 0; i < saved.size(); ++i) r[A0 + i] = saved[i];
    r[A14] = awards.rounds[0];
    return reset_round_awards(c);
}

namespace {
uint32_t normalize_awards(gsp_t *c)
{
    // Only the first player with two perfects gets a double perfect.
    for (auto table : awards.matches) {
        const auto perfect = table + G::PERFECT_AWD * 8;
        if (signed_byte(c, perfect) != 4) continue;
        write_raw(c, perfect, 8, 0);
        const auto twice = table + G::DBL_PERFECT_AWD * 8;
        write_raw(c, twice, 8, signed_byte(c, twice) + 5);
        break;
    }
    uint32_t block_count = 0;
    for (auto table : awards.matches) {
        const auto blocks = table + G::BLOCKS_AWD * 8;
        block_count = signed_byte(c, blocks);
        if (static_cast<int32_t>(block_count) >= 4) write_raw(c, blocks, 8, 5);
    }
    return block_count;
}

uint32_t collect_award_icons(gsp_t *c, unsigned side)
{
    const auto total = awards.totals[side];
    auto count = rd_long(c, total);
    for (unsigned award = 0; award < G::NUM_AWARDS; ++award)
        count += read_raw(c, awards.matches[side] + award * 8, 8);
    wr_long(c, total, count);
    return count;
}
} // namespace

void normalize_match_awards(gsp_t *c) { normalize_awards(c); }

bool combine_match_awards(gsp_t *c)
{
    gsp_sub(c, normalize_awards(c), 4, 0);
    c->r[A10] = saved_register_value(c, c->r[A10]);
    set_result_flags(c, c->r[A9] = saved_register_value(c, c->r[A9]));
    return true;
}

void credit_match_icons(gsp_t *c, unsigned side) { collect_award_icons(c, side); }

bool total_match_icons(gsp_t *c)
{
    auto &r = c->r;
    const bool right = r[A8] != 0;
    r[A8] = collect_award_icons(c, right);
    const auto last = awards.matches[right] + (G::NUM_AWARDS - 1) * 8;
    r[A14] = read_raw(c, last, 8);
    r[A9] = gsp_add(c, last, 8, 0);
    r[A10] = awards.totals[right];
    r[A11] = 0;
    return true;
}

bool quick_victory(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A0, A1, A2}) push_word(c, r[reg]);
    const auto time = load_field(c, awards.clock, 1);
    r[A0] = time & 15;
    r[A2] = time >> 16;
    r[A1] = r[A0] * 10 + r[A2];
    gsp_sub(c, r[A1], 69, 0);
    if (r[A1] > 69) credit_wrestler(c, r[A10], G::QUICK_AWD, AwardScope::round);
    for (auto reg : {A2, A1, A0}) r[reg] = pop_word(c);
    return true;
}

void grant_round_victory_awards(gsp_t *c, uint32_t wrestler)
{
    const auto time = rd_long(c, awards.clock);
    if ((time & 15) * 10 + (time >> 16) > 69)
        grant_award(c, wrestler, G::QUICK_AWD, AwardScope::round);
    const bool right = read_raw(c, wrestler + eq::plyr::PLYR_SIDE, 8) != 0;
    if (rd_word(c, awards.status) & (right ? 1 : 2))
        grant_award(c, wrestler, G::DFT_HUMAN_AWD, AwardScope::round);
    if (rd_long(c, awards.comeback + 32 * right))
        grant_award(c, wrestler, G::COMEBACK_AWD, AwardScope::round);
}

bool defeated_human(gsp_t *c)
{
    save_register(c, c->r[A9]);
    const bool right = read_raw(c, c->r[A10] + eq::plyr::PLYR_SIDE, 8) != 0;
    if (rd_word(c, awards.status) & (right ? 1 : 2))
        credit_wrestler(c, c->r[A10], G::DFT_HUMAN_AWD, AwardScope::round);
    c->r[A9] = restore_register(c);
    return true;
}

bool comeback_victory(gsp_t *c)
{
    save_register(c, c->r[A9]);
    const bool right = read_raw(c, c->r[A10] + eq::plyr::PLYR_SIDE, 8) != 0;
    if (load_field(c, awards.comeback + 32 * right, 1))
        credit_wrestler(c, c->r[A10], G::COMEBACK_AWD, AwardScope::round);
    c->r[A9] = restore_register(c);
    return true;
}

bool redeem_streak(gsp_t *c)
{
    auto &r = c->r;
    for (auto reg : {A0, A9, A10}) push_word(c, r[reg]);
    r[A0] = r[A10];
    const bool right = read_raw(c, r[A0] + eq::plyr::PLYR_SIDE, 8) != 0;
    r[A10] = awards.streak + 32 * right;
    r[A9] = load_field(c, r[A10], 1);
    set_result_flags(c, r[A9]);
    if (r[A9]) {
        credit_wrestler(c, r[A0], G::FIVE_WINS_AWD, AwardScope::match);
        c->z = 1;
        store_field(c, r[A10], 1, 0);
    }
    for (auto reg : {A10, A9, A0}) r[reg] = pop_word(c);
    return true;
}

bool reset_round_awards(gsp_t *c)
{
    // The countdown in the original leaves the last byte intact.
    for (unsigned i = 1; i < G::NUM_AWARDS * 2; ++i) {
        write_raw(c, c->r[A14], 8, 0);
        c->r[A14] = gsp_add(c, c->r[A14], 8, 0);
    }
    store_field(c, awards.comeback, 1, 0);
    store_field(c, awards.comeback + c->fs[1], 1, 0);
    c->r[A1] = saved_register_value(c, c->r[A1]);
    set_result_flags(c, c->r[A0] = saved_register_value(c, c->r[A0]));
    return true;
}

void clear_streak_awards(gsp_t *c, uint32_t table)
{
    for (unsigned i = 1; i < G::NUM_AWARDS; ++i) {
        store_field(c, table, 0, 0);
        table += c->fs[0];
    }
    c->r[A14] = table;
    c->r[A1] = saved_register_value(c, c->r[A1]);
    set_result_flags(c, c->r[A0] = saved_register_value(c, c->r[A0]));
}

bool reset_streak_awards(gsp_t *c)
{
    clear_streak_awards(c, c->r[A14]);
    return true;
}

bool clear_icon_total(gsp_t *c)
{
    const bool right = c->r[A8] != 0;
    set_result_flags(c, c->r[A8]);
    c->r[A8] = 0;
    c->z = 1;
    store_field(c, awards.totals[right], 1, 0);
    return true;
}

void arm_streak_award(gsp_t *c, uint32_t streak, uint32_t side, uint32_t process_stack)
{
    auto &r = c->r;
    set_result_flags(c, streak);
    if (!streak) return;
    // Keep the scratch words in the serialized process slot.
    store_field(c, process_stack - c->fs[1], 1, r[A0]);
    store_field(c, process_stack - 2 * c->fs[1], 1, streak);
    r[A2] = gsp_add(c, awards.streak, side << 5, 0);
    store_field(c, r[A2], 1, streak % 5 == 0);
    r[A1] = saved_register_value(c, streak);
    set_result_flags(c, r[A0] = saved_register_value(c, r[A0]));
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
        {"arm_winstreak_award", [](gsp_t *c) {
            arm_streak_award(c, c->r[A1], c->r[A2], c->r[A12]);
            return returns(c);
        }},
        {"check_for_award_for_winstreak", [](gsp_t *c) { redeem_streak(c); return returns(c); }},
    };
    for (const auto &entry : entries) {
        const auto address = s(entry.name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, entry.run, entry.name)) {
            error = std::string("cannot register ") + entry.name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
