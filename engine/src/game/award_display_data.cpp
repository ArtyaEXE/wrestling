// AWARD.ASM prepares the bonus bar records, icon strip and shared powerups.
#include "game/award_icons.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
struct {
    uint32_t labels, icons, hundred, width, requests[2], block, combo, ring_out, no_ring, hyper, meters;
} data;

template<bool (*Prepare)(gsp_t *)>
int award_entry(gsp_t *c) { return Prepare(c) ? returns(c) : 1; }

} // namespace

unsigned build_award_rows(gsp_t *c, uint32_t counters, uint32_t row)
{
    // Each nonzero award gets a record even when only six bars can be shown.
    unsigned count = 0;
    for (unsigned i = 0; i < G::NUM_AWARDS; ++i) {
        const auto value = gsp_sext(read_raw(c, counters + i * 8, 8), 8);
        if (!value) continue;
        wr_long(c, row, value);
        wr_long(c, row + 32, static_cast<int32_t>(value) >= 5);
        wr_long(c, row + 64, rd_long(c, data.labels + i * 32));
        row += 96;
        ++count;
    }
    return count;
}

bool prepare_award_rows(gsp_t *c)
{
    const auto count = build_award_rows(c, c->r[A10], c->r[A7]);
    gsp_sub(c, count, 6, 0);
    c->r[A10] = std::min(count, 6u);
    return true;
}

void align_award_bar_icons(gsp_t *c, uint32_t entry, bool right)
{
    for (auto object = rd_long(c, entry); object; object = rd_long(c, entry += 32)) {
        const auto width = rd_word(c, rd_long(c, object + eq::display::OIMG));
        // AWARD writes relative to the record cursor here.
        const auto x = entry + eq::display::OXPOS;
        wr_word(c, x, rd_word(c, x) + (right ? width : 0u - width));
    }
}

bool offset_bonus_text(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A9]);
    r[A9] = gsp_sub(c, r[A9], 3 * 32, 0);
    while ((r[A0] = load_field(c, r[A9], 1)) != 0) {
        const auto image = load_field(c, r[A0] + eq::display::OIMG, 1);
        r[A14] = rd_word(c, image);
        if (!r[A8]) r[A14] = 0u - r[A14];
        const auto x = r[A9] + eq::display::OXPOS;
        store_field(c, x, 0, rd_word(c, x) + r[A14]);
        r[A9] = gsp_add(c, r[A9], 32, 0);
    }
    r[A9] = restore_register(c);
    return true;
}

bool prepare_icon_strip(gsp_t *c)
{
    auto cursor = c->r[A9] + 32; // The first slot is reserved for the title.
    uint32_t width = 0;
    const auto append = [&](uint32_t image) {
        store_field(c, cursor, 1, image);
        cursor += c->fs[1];
        width = gsp_add(c, width, rd_word(c, image), 0);
    };
    const auto points = c->r[A1];
    if (static_cast<int32_t>(points) >= 100) {
        append(data.hundred);
    } else {
        if (static_cast<int32_t>(points) >= 10)
            append(load_field(c, data.icons + 32 * (1 + points / 10), 1));
        auto ones = points % 10;
        if (ones >= 5) {
            append(load_field(c, data.icons + 32, 1));
            ones -= 5;
        }
        set_result_flags(c, ones);
        for (unsigned i = 0; i < ones; ++i) append(load_field(c, data.icons, 1));
    }
    store_field(c, data.width, 1, gsp_srl(c, width, 1));
    c->z = 1;
    store_field(c, cursor, 1, 0);
    return true;
}


ActivePowerups apply_requested_powerups(gsp_t *c)
{
    auto left = rd_long(c, data.requests[0]);
    auto right = rd_long(c, data.requests[1]);
    const auto shared = left & right & G::BOTH_P_MASK;
    left = (left & ~G::BOTH_P_MASK) | shared;
    right = (right & ~G::BOTH_P_MASK) | shared;
    wr_long(c, data.requests[0], left);
    wr_long(c, data.requests[1], right);
    wr_word(c, data.block, left & G::BLOCKING_OFF ? 0x2020 : 0);
    wr_word(c, data.combo, left & G::COMBOS_ON);
    wr_word(c, data.ring_out, left & G::RING_OUTS_ON);
    wr_word(c, data.no_ring, left & G::NO_RING);
    wr_word(c, data.hyper, (left & G::HYPER_MATCH_ON) != 0);
    wr_word(c, data.meters, (left | right) & G::D_METERS_ON);
    return {left, right, shared};
}

void apply_match_powerups(gsp_t *c)
{
    const auto active = apply_requested_powerups(c);
    auto &r = c->r;
    r[A9] = active.left;
    r[A10] = active.left | active.right;
    r[A11] = active.shared;
    set_result_flags(c, r[A10]);
    r[A8] = r[A10] & G::D_METERS_ON;
    c->z = r[A8] == 0;
}

void bind_award_display_data(const Symbols &s)
{
    data = {s("award_text"), s("bbicon_table"), s("BICON_100A"), s("icon_string_width"),
            {s("p1powerup_request"), s("p2powerup_request")}, s("blocking_off"), s("instant_combos_on"),
            s("ring_out_on"), s("no_ring_on"), s("hyper_speed_on"), s("drone_meters_on")};
}

bool register_award_display_data(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_award_display_data(s);
    struct Entry { const char *name; gsp_native_fn run; };
    const Entry entries[] = {
        {"get_num_awards", award_entry<prepare_award_rows>},
        {"adjust_text_position", award_entry<offset_bonus_text>},
        {"get_bonus_icons", award_entry<prepare_icon_strip>},
        {"get_powerups", [](gsp_t *c) { apply_match_powerups(c); return returns(c); }}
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
