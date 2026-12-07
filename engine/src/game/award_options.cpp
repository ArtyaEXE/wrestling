#include "game/fighter_motion.h"
#include "game/award_icons.h"
#include "game/held_controls.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/player_hints.h"
#include "game/process_pool.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
constexpr auto left_bar = G::TYPVELALWAYS + 0x10;
constexpr auto right_bar = left_bar + 1;
constexpr uint32_t travel = 125, speed = 25;
constexpr auto flags = eq::sys::DMAWNZ | D::M_3D | D::M_SCRNREL;

uint32_t hints[2];
struct {
    uint32_t objects, status, finishing, requests, labels, image, blue, red, font;
    uint32_t show, close, instant, sleep, die, player_entry, bar_wake, bar_return;
    uint32_t finish_wake, close_wake, hold_wake, input_wake;
} options;

native::Probe hint_disabled("dufus_msg_off: human"), hint_drone("dufus_msg_off: drone");
native::Probe slide("move_pu_bars_on: a tick"), moved("move_pu_bars_on: matched object"),
              finished("move_pu_bars_on: returned");
native::Probe inactive("award options: inactive player"), finisher("award options: waiting for finisher"),
              row("award options: bonus row"), visible("award options: waiting to close");
native::Probe show_enter("show_options"), ignored("show_options: not asked"),
              flash("show_options: instant combos"), pressed("show_options: a button");

bool is_human(gsp_t *c, uint32_t fighter)
{
    return static_cast<int16_t>(read_raw(c, fighter + eq::plyr::PLYRNUM, 16)) < 2;
}

uint32_t hint_flags(gsp_t *c, uint32_t fighter)
{
    return hints[read_raw(c, fighter + eq::plyr::PLYR_SIDE, 8) != 0];
}

int wait_to_close(gsp_t *c, const ProcessLocals &saved)
{
    native::hit(visible);
    return sleep_task(c, options.sleep, 1, options.close_wake, saved);
}

struct BarSlide {
    uint32_t side, id, velocity, distance;
    ProcessLocals saved() const { return {side, id, velocity, distance}; }
};

int slide_bars(gsp_t *c, const BarSlide &bars)
{
    native::hit(slide);
    for (auto object = rd_long(c, options.objects); object; object = rd_long(c, object)) {
        if (rd_word(c, object + D::OID) != bars.id) continue;
        native::hit(moved);
        const auto x = object + D::OXPOS;
        wr_word(c, x, rd_word(c, x) + bars.velocity);
    }
    return sleep_task(c, options.sleep, 1, options.bar_wake, bars.saved());
}

int start_bars(gsp_t *c, const ProcessTask &task, unsigned words)
{
    const auto &parent = task.locals;
    if (!reserve_presentation(c, task.slot, PowerupSlide{parent.a8, parent.a9, parent.a10, parent.a11}, words)) return 1;
    const bool right = parent.a8 != 0;
    return slide_bars(c, {parent.a8, right ? right_bar : left_bar, right ? 0u - speed : speed, travel});
}

int start_saved_bars(gsp_t *c)
{
    const auto task = read_process_task(c);
    const auto words = read_presentation_words(c, task.slot, 1);
    if (!words || (*words)[0] != options.bar_return) return invalid_presentation(c);
    return start_bars(c, task, 4);
}

int resume_bars(gsp_t *c)
{
    const auto [owner, saved] = read_process_task(c);
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    auto *pending = slot->presentation_if<PowerupSlide>();
    if (!pending) {
        if (slot->presentation) return invalid_presentation(c);
        const auto words = read_presentation_words(c, owner, 5);
        if (!words) return invalid_presentation(c);
        const auto &board_words = *words;
        if (board_words[4] != options.bar_return) return invalid_presentation(c);
        restore_presentation(*slot, PowerupSlide{board_words[3], board_words[2], board_words[1], board_words[0]});
        pending = slot->presentation_if<PowerupSlide>();
    }
    const BarSlide bars{saved.a8, saved.a9, saved.a10, saved.a11 - speed};
    if (bars.distance) return slide_bars(c, bars);
    native::hit(finished);
    const ProcessLocals parent{pending->side, pending->request, pending->choice, pending->y};
    finish_presentation(c, *slot, 5);
    return wait_to_close(c, parent);
}

bool add_bonus_row(gsp_t *c, uint32_t owner, bool right, uint32_t option, uint32_t y)
{
    const auto id = right ? right_bar : left_bar;
    const auto bar_flags = flags | (right ? 0 : D::M_FLIPH);
    const auto palette = right ? options.red : options.blue;
    const SpriteStart bar{options.image, bar_flags, id, (right ? 399u : 0u) << 16, y, 0x1800, 0, 0};
    if (!add_palette_sprite(c, owner, bar, palette, kGspBack, 2)) return false;
    const auto x = right ? 400 + travel / 2 : 0u - travel / 2;
    const auto label = rd_long(c, options.labels + 32 * option);
    const SpriteStart text{label, flags, id, x << 16, y, 0x1810, 0, 0};
    return bool(add_palette_sprite(c, owner, text, options.font, kGspBack, 2));
}

int prepare_player_options(gsp_t *c, uint32_t owner, ProcessLocals saved)
{
    if (rd_word(c, options.finishing)) {
        native::hit(finisher);
        return sleep_task(c, options.sleep, 10, options.finish_wake, saved);
    }
    const auto request = rd_long(c, options.requests + 32 * saved.a8);
    auto y = 210u << 16;
    for (unsigned index = G::NUM_POWERUPS; index; --index) {
        const auto option = index - 1;
        if (!(request & (1u << option))) continue;
        native::hit(row);
        if (!add_bonus_row(c, owner, saved.a8 != 0, option, y)) return 1;
        y -= 15u << 16;
    }
    return start_bars(c, {owner, {saved.a8, request, UINT32_MAX, y}}, 5);
}

int start_player_options(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    saved.a9 = rd_word(c, options.status);
    if (saved.a9 & (1u << (saved.a8 & 31))) return prepare_player_options(c, owner, saved);
    native::hit(inactive);
    return die(c, options.die);
}

int show_options(gsp_t *c)
{
    auto [owner, saved] = read_process_task(c);
    if (!rd_word(c, options.show)) {
        native::hit(ignored);
        return die(c, options.die);
    }
    native::hit(show_enter);
    const auto powerups = apply_requested_powerups(c);
    saved = {0, powerups.left, powerups.left | powerups.right, powerups.shared};
    wr_word(c, options.close, 0);
    for (uint32_t side : {0u, 1u}) {
        saved.a8 = side;
        if (!spawn_process(c, owner, 0, options.player_entry, saved) &&
            !create_child_with_diagnostics(c, owner, 0, options.player_entry, saved, 0)) return 1;
    }
    if (rd_word(c, options.instant)) {
        native::hit(flash);
        for (uint32_t side : {0u, 1u}) {
            saved.a10 = side;
            if (!flash_player_meter(c, owner, side, powerups.shared)) return 1;
        }
    }
    return sleep_task(c, options.sleep, D::TSEC, options.hold_wake, saved);
}

int wait_options(gsp_t *c, const ProcessLocals &saved)
{
    return sleep_task(c, options.sleep, 1, options.input_wake, saved);
}

int begin_options_input(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    saved.a9 = D::TSEC * 2;
    return wait_options(c, saved);
}

int finish_options(gsp_t *c)
{
    auto saved = read_process_task(c).locals;
    if (poll_held_controls(c, HeldControls::active_buttons)) native::hit(pressed);
    else if (--saved.a9) return wait_options(c, saved);
    wr_word(c, options.close, 1);
    delete_objects_by_id(c, right_bar);
    delete_objects_by_id(c, left_bar);
    wr_word(c, options.show, 0);
    return die(c, options.die);
}

int disable_hint_entry(gsp_t *c)
{
    const auto fighter = Process(c).base;
    auto &r = c->r;
    const auto slot = fighter_word(c, fighter, FighterWord::roster_slot);
    gsp_sub(c, slot, 2, 0);
    if (static_cast<int32_t>(slot) < 2) {
        native::hit(hint_disabled);
        r[A1] = gsp_sub(c, r[A1], 1, 0);
        const auto address = hint_flags(c, fighter);
        const auto prior = rd_long(c, address);
        set_result_flags(c, prior);
        const auto remaining = prior & ~gsp_sll(c, 1, r[A1] & 31);
        c->z = remaining == 0;
        wr_long(c, address, remaining);
    } else native::hit(hint_drone);
    return returns(c);
}
} // namespace

void bind_player_hints(const Symbols &s)
{
    hints[0] = s("p1dufus_msg_flags");
    hints[1] = s("p2dufus_msg_flags");
}

void disable_fighter_hint(gsp_t *c, uint32_t fighter, unsigned hint)
{
    if (!is_human(c, fighter)) {
        native::hit(hint_drone);
        return;
    }
    native::hit(hint_disabled);
    const auto address = hint_flags(c, fighter);
    wr_long(c, address, rd_long(c, address) & ~(1u << ((hint - 1) & 31)));
}

void reset_fighter_hints(gsp_t *c, unsigned side)
{
    wr_long(c, hints[side != 0], 0xf);
}

bool register_award_options(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_object_lists(s);
    bind_process_lists(s);
    bind_player_hints(s);
    bind_held_controls(s);
    bind_combo_counter(s);
    bind_award_display_data(s);
    options = {s("OBJLST"), s("PSTATUS"), s("in_finish_move"), s("p1powerup_request"), s("pu_bar_text"),
               s("BONUSBAR"), s("DPLT_B_P"), s("DPLT_R_P"), s("WINFONT"), s("do_show_options"), s("show_options_die"),
               s("instant_combos_on"), s("PRCSLP"), s("SUCIDE"), s("show_player_options"),
               s("AWARD::__blk520.list_end.wake"), s("__blk526#wait_die"), s("AWARD::fini_wait.wake"),
               s("AWARD::__blk526.wait_die.wake"), s("AWARD::__blk510.no.wake"), s("AWARD::__blk510.show_opt_wait.wake")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("dufus_msg_off"), disable_hint_entry},
        {s("reset_dufus_msgs"), [](gsp_t *c) {
            reset_fighter_hints(c, c->r[A0]);
            set_result_flags(c, c->r[A0]);
            return returns(c);
        }},
        {s("show_options"), show_options}, {options.hold_wake, begin_options_input}, {options.input_wake, finish_options},
        {options.player_entry, start_player_options},
        {options.finish_wake, [](gsp_t *c) {
            const auto [owner, saved] = read_process_task(c);
            return prepare_player_options(c, owner, saved);
        }},
        {options.close_wake, [](gsp_t *c) {
            return rd_word(c, options.close) ? die(c, options.die) : wait_to_close(c, read_process_task(c).locals);
        }},
        {s("move_pu_bars_on"), start_saved_bars},
        {options.bar_wake, resume_bars},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (register_native_entry(address, entry, "powerup options")) continue;
        error = "cannot register powerup options";
        return false;
    }
    return true;
}
} // namespace wwf::game
