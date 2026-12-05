#include "game/fighter_motion.h"
#include "game/award_icons.h"
#include "game/held_controls.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/process_pool.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
constexpr unsigned record_size = 6 * 32, row_size = 3 * 32, max_bars = G::NUM_AWARDS * 2;
constexpr unsigned display_interval = D::TSEC * 3 / 4;
constexpr uint32_t end_x = 180;
constexpr int32_t text_inset = (end_x + 22) / 2;
constexpr std::array<int32_t, 3> icon_insets{22, 37, 52};
constexpr uint32_t sprite_flags = eq::sys::DMAWNZ | D::M_3D | D::M_SCRNREL;
constexpr uint32_t position(int32_t pixels) { return static_cast<uint32_t>(pixels) << 16; }
constexpr auto speed = position(20);

struct {
    uint32_t sleep, die, rumble, bars, state, completed, rows, counters[2], image, palettes[2], one, five, ten;
    uint32_t bar_entry, start_return[5], delete_return[5];
    uint32_t bar_wait, slide_out_wake, second_state_wake, slide_in_start, slide_in_wake, keep_wake;
    uint32_t state_wake, end_wake, fast_wake;
} awards;

native::Probe none("create_player_awards: no awards"), made("create_player_awards: a bar"),
              two("create_player_awards: 2nd icon"), three("create_player_awards: 3rd icon");
native::Probe small("get_bbicons: under 5"), four("get_bbicons: 4 shown as 3"),
              middle("get_bbicons: 5-9"), ten("get_bbicons: 10 or more");
native::Probe outward("zip_award_bar: out"), inward("zip_award_bar: back in"),
              last("zip_award_bar: the last bar stays");
native::Probe rumble("create_end_rnd_awards: rumble"), fast("create_end_rnd_awards: a button: quick"),
              next("create_end_rnd_awards: next state"), complete("create_end_rnd_awards: all shown"),
              abort_hold("create_end_rnd_awards: end wait cut short");

void award_icon_images(gsp_t *c, uint32_t points, uint32_t cursor)
{
    const auto append = [&](uint32_t image) {
        wr_long(c, cursor, image);
        cursor += 32;
    };
    if (points < 5) {
        native::hit(small);
        if (points == 4) native::hit(four);
        for (unsigned index = 0; index < std::min(points, 3u); ++index) append(awards.one);
    } else if (points < 10) {
        native::hit(middle);
        for (unsigned index = 0; index < std::min(points - 5, 2u); ++index) append(awards.one);
        append(awards.five);
    } else {
        native::hit(ten);
        append(awards.ten);
    }
    wr_long(c, cursor, 0);
}

struct AwardBar {
    uint32_t record;

    uint32_t end_position(gsp_t *c) const { return rd_word(c, record + 5 * 32); }
    bool is_final(gsp_t *c) const { return rd_word(c, record + 5 * 32 + 16) != 0; }
    uint32_t sprite(gsp_t *c, unsigned part) const { return rd_long(c, record + part * 32); }
};

bool add_award_part(gsp_t *c, uint32_t owner, AwardBar bar, unsigned part, const SpriteStart &sprite,
                    unsigned depth, std::optional<uint32_t> palette = {})
{
    const auto caller = awards.start_return[part];
    const auto created = palette ? add_palette_sprite(c, owner, sprite, *palette, caller, depth)
                                 : create_foreground_sprite(c, owner, sprite, caller, depth);
    if (!created) return false;
    wr_long(c, bar.record + part * 32, *created);
    return true;
}

bool make_award_bar(gsp_t *c, uint32_t owner, bool right, AwardBar bar, uint32_t row, uint32_t &z, unsigned depth)
{
    constexpr auto y = position(230);
    const auto start = right ? 399 : 0;
    const auto id = G::TYPVELALWAYS;
    const auto palette = awards.palettes[right];
    const auto flags = sprite_flags | (right ? 0 : D::M_FLIPH);
    if (!add_award_part(c, owner, bar, 0, {awards.image, flags, id, position(start), y, z, 0, 0}, depth, palette))
        return false;
    z += 0x10;
    const auto text = rd_long(c, row + 64);
    const auto text_x = position(start + (right ? text_inset : -text_inset));
    if (!add_award_part(c, owner, bar, 1, {text, sprite_flags, id, text_x, y, z, 0, 0}, depth)) return false;
    award_icon_images(c, rd_long(c, row), bar.record + 64);
    for (unsigned i = 0; i < icon_insets.size(); ++i) {
        const auto icon = bar.sprite(c, i + 2);
        if (i && !icon) {
            for (unsigned blank = i; blank < icon_insets.size(); ++blank) wr_long(c, bar.record + (blank + 2) * 32, 0);
            break;
        }
        if (i) native::hit(i == 1 ? two : three);
        z += 0x10;
        const auto x = position(start + (right ? icon_insets[i] : -icon_insets[i]));
        if (!add_award_part(c, owner, bar, i + 2, {icon, sprite_flags, id, x, y, z, 0, 0}, depth)) return false;
    }
    wr_word(c, bar.record + 5 * 32, right ? 399u - end_x : end_x);
    wr_word(c, bar.record + 5 * 32 + 16, 0);
    align_award_bar_icons(c, bar.record + 3 * 32, right);
    return true;
}

bool present_player_awards(gsp_t *c, uint32_t owner, uint32_t side, unsigned caller_depth)
{
    const bool right = side != 0;
    const auto start = awards.bars + max_bars * record_size * right;
    const auto rows = awards.rows + max_bars * row_size * right;
    const auto count = std::min(build_award_rows(c, awards.counters[right], rows), 6u);
    if (!count) {
        native::hit(none);
        wr_long(c, awards.completed, rd_long(c, awards.completed) + 1);
        return true;
    }
    uint32_t z = 0x1800;
    for (unsigned index = 0; index < count; ++index) {
        native::hit(made);
        const AwardBar bar{start + index * record_size};
        if (!make_award_bar(c, owner, right, bar, rows + index * row_size, z, caller_depth + 4)) return false;
        const ProcessLocals child{side, bar.record + record_size, count - index, index + 1};
        if (!spawn_process(c, owner, G::AWARD_PID, awards.bar_entry, child) &&
            !create_child_with_diagnostics(c, owner, G::AWARD_PID, awards.bar_entry, child, caller_depth + 3)) return false;
    }
    wr_word(c, start + count * record_size - 16, 1);
    return true;
}

int remove_bar(gsp_t *c, AwardBar bar)
{
    for (unsigned part = 0; part < 5; ++part) {
        const auto sprite = bar.sprite(c, part);
        if (part >= 3 && !sprite) break;
        if (!remove_foreground_object(c, sprite, 1, awards.delete_return[part])) return 1;
    }
    return die(c, awards.die);
}

int keep_last_bar(gsp_t *c, ProcessLocals saved)
{
    const auto completed = rd_long(c, awards.completed);
    if (completed == 4) return remove_bar(c, {saved.a9});
    saved.a10 = completed;
    return sleep_task(c, awards.sleep, 1, awards.keep_wake, saved);
}

int wait_until_bar_passes(gsp_t *c, ProcessLocals saved)
{
    const auto stage = rd_long(c, awards.state);
    saved.a10 = stage;
    if (static_cast<int32_t>(saved.a11) <= static_cast<int32_t>(stage))
        return sleep_task(c, awards.sleep, 3, awards.slide_in_start, saved);
    return sleep_task(c, awards.sleep, 1, awards.second_state_wake, saved);
}

int advance_bar(gsp_t *c, ProcessLocals saved, uint32_t velocity, uint32_t wake)
{
    const AwardBar bar{saved.a9};
    for (unsigned part = 0; part < 5; ++part) {
        const auto sprite = bar.sprite(c, part);
        saved.a10 = sprite;
        if (part >= 3 && !sprite) break;
        const auto x = sprite + D::OXVAL;
        wr_long(c, x, rd_long(c, x) + velocity);
    }
    return sleep_task(c, awards.sleep, 1, wake, saved);
}

int begin_bar_slide(gsp_t *c, const ProcessTask &task, AwardBarSlide slide, uint32_t wake)
{
    if (!reserve_presentation(c, task.slot, slide, 2)) return 1;
    return advance_bar(c, task.locals, slide.velocity, wake);
}

int start_bar_slide(gsp_t *c)
{
    auto task = read_process_task(c);
    auto &saved = task.locals;
    const auto stage = rd_long(c, awards.state);
    if (stage != saved.a11) {
        saved.a10 = stage;
        return sleep_task(c, awards.sleep, 1, awards.bar_wait, saved);
    }
    native::hit(outward);
    if (!play_task_sound(c, 0xb6)) return 1;
    saved.a9 -= record_size;
    ++saved.a11;
    return begin_bar_slide(c, task, {AwardBar{saved.a9}.end_position(c), saved.a8 ? 0u - speed : speed},
                           awards.slide_out_wake);
}

int continue_bar_slide(gsp_t *c, bool out)
{
    auto [owner, saved] = read_process_task(c);
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    auto *slide = slot->presentation_if<AwardBarSlide>();
    if (!slide) {
        if (slot->presentation) return invalid_presentation(c);
        const auto words = read_presentation_words(c, owner, 2);
        if (!words || ((*words)[0] != speed && (*words)[0] != 0u - speed)) return invalid_presentation(c);
        restore_presentation(*slot, AwardBarSlide{(*words)[1], (*words)[0]});
        slide = slot->presentation_if<AwardBarSlide>();
    }
    const AwardBar bar{saved.a9};
    if (rd_word(c, bar.sprite(c, 0) + D::OXPOS) != slide->target)
        return advance_bar(c, saved, slide->velocity, out ? awards.slide_out_wake : awards.slide_in_wake);
    finish_presentation(c, *slot, 2);
    if (!out) return remove_bar(c, bar);
    if (!bar.is_final(c)) return wait_until_bar_passes(c, saved);
    native::hit(last);
    wr_long(c, awards.completed, rd_long(c, awards.completed) + 1);
    return keep_last_bar(c, saved);
}

int retract_bar(gsp_t *c)
{
    const auto task = read_process_task(c);
    const bool right = task.locals.a8 != 0;
    native::hit(inward);
    return begin_bar_slide(c, task, {right ? 399u : 0u, right ? speed : 0u - speed}, awards.slide_in_wake);
}

int wait_award_stage(gsp_t *c, const ProcessLocals &saved)
{
    return sleep_task(c, awards.sleep, 1, awards.state_wake, saved);
}

int check_award_stage(gsp_t *c, ProcessLocals saved)
{
    saved.a10 = rd_long(c, awards.completed);
    if (saved.a10 != 1) return wait_award_stage(c, saved);
    native::hit(complete);
    credit_match_icons(c, 0);
    credit_match_icons(c, 1);
    saved.a8 = D::TSEC / 2;
    return sleep_task(c, awards.sleep, 1, awards.end_wake, saved);
}

int poll_award_stage(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    if (poll_held_controls(c, HeldControls::active_buttons)) {
        native::hit(fast);
        return sleep_task(c, awards.sleep, 5, awards.fast_wake, saved);
    }
    if (--saved.a9) return check_award_stage(c, saved);
    native::hit(next);
    wr_long(c, awards.state, ++saved.a8);
    saved.a9 = display_interval;
    return wait_award_stage(c, saved);
}

int advance_quickly(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    wr_long(c, awards.state, ++saved.a8);
    return check_award_stage(c, saved);
}

int finish_awards(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    if (poll_held_controls(c, HeldControls::active_buttons)) native::hit(abort_hold);
    else if (--saved.a8) return sleep_task(c, awards.sleep, 1, awards.end_wake, saved);
    wr_long(c, awards.completed, 3);
    return die(c, awards.die);
}

int start_round_awards(gsp_t *c)
{
    const auto [owner, saved] = read_process_task(c);
    if (rd_word(c, awards.rumble)) {
        native::hit(rumble);
        return die(c, awards.die);
    }
    normalize_match_awards(c);
    for (unsigned i = 0; i < max_bars * record_size * 2; i += 32) wr_long(c, awards.bars + i, 0);
    wr_long(c, awards.state, 0);
    const auto side = fighter_word(c, saved.a10, FighterWord::team);
    if (!present_player_awards(c, owner, side, 1)) return 1;
    wr_long(c, awards.state, 1);
    return wait_award_stage(c, {1, display_interval, 0, 0});
}
} // namespace

bool register_award_bars(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_held_controls(s);
    bind_award_display_data(s);
    bind_award_totals(s);
    bind_process_lists(s);
    bind_sound_effects(s);
    awards = {s("PRCSLP"), s("SUCIDE"), s("royal_rumble"), s("bar_obj_ptr"), s("player_award_state"),
              s("award_ok_to_die"), s("picon"), {s("p1mtch_award"), s("p2mtch_award")}, s("BONUSBAR"),
              {s("DPLT_B_P"), s("DPLT_R_P")}, s("BICON_1"), s("BICON_5"), s("BICON_10"), s("zip_award_bar"),
              {s("AWARD::__blk262#do_bar.after_beginobjp"), s("AWARD::__blk262#do_text.after_beginobj"),
               s("AWARD::__blk262#do_icon_1.after_beginobj"), s("AWARD::__blk262#do_icon_2.after_beginobj"),
               s("AWARD::__blk262#do_icon_3.after_beginobj")},
              {s("AWARD::__blk239#zip_exit.after_delobj.1"), s("AWARD::__blk239#zip_exit.after_delobj.2"),
               s("AWARD::__blk239#zip_exit.after_delobj.3"), s("AWARD::__blk239#zip_exit.after_delobj.4"),
               s("AWARD::__blk239#zip_exit.after_delobj.5")},
              s("AWARD::zip_award_bar.wake"), s("AWARD::__blk239.zout_done.wake"), s("AWARD::__blk239.wait_2nd_state.wake"),
              s("AWARD::__blk239.zip_in.wake"), s("AWARD::__blk239.zin_done.wake"), s("AWARD::__blk239.no_zip_in_wait.wake"),
              s("AWARD::__blk281.state_loop1.wake"), s("AWARD::__blk281.wait.wake"), s("AWARD::__blk281.quick_states.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("get_bbicons"), [](gsp_t *c) {
            award_icon_images(c, rd_long(c, c->r[A0]), c->r[A9]);
            c->z = 1;
            return returns(c);
        }},
        {s("create_player_awards"), [](gsp_t *c) {
            return present_player_awards(c, Process(c).base, c->r[A8], 0) ? returns(c) : 1;
        }},
        {awards.bar_entry, start_bar_slide}, {awards.bar_wait, start_bar_slide},
        {awards.slide_out_wake, [](gsp_t *c) { return continue_bar_slide(c, true); }},
        {awards.second_state_wake, [](gsp_t *c) { return wait_until_bar_passes(c, read_process_task(c).locals); }},
        {awards.slide_in_start, retract_bar}, {awards.slide_in_wake, [](gsp_t *c) { return continue_bar_slide(c, false); }},
        {awards.keep_wake, [](gsp_t *c) { return keep_last_bar(c, read_process_task(c).locals); }},
        {s("create_end_rnd_awards"), start_round_awards}, {awards.state_wake, poll_award_stage},
        {awards.fast_wake, advance_quickly}, {awards.end_wake, finish_awards},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (register_native_entry(address, entry, "award bars")) continue;
        error = "cannot register the award bars";
        return false;
    }
    return true;
}
} // namespace wwf::game
