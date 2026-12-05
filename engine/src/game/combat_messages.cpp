#include "game/fighter_motion.h"
#include "game/announcer_queue.h"
#include "game/award_icons.h"
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
constexpr uint32_t second_wind_name = 41;
constexpr uint32_t announcement_ticks = 50;
constexpr uint32_t regular_depth = 0x1801, multiplier_depth = 0x1803, name_depth = 0x1805;

struct {
    uint32_t occupied, shown, names, side_options, no_debris, reduce_bog, damage_multiple, audited, bad_audit, rumble;
    uint32_t risk_image, damage_image, first_image, reversal_image, combo_image, wind_image;
    uint32_t plate, risk_voice, reversal_task, sleep, die, taunt_wake, regular_wake, name_wake;
} message;

native::Probe names_off("DO_THIS_MESS: move names off"), name_plate("DO_THIS_MESS: message"),
    already_named("MOVE_NAME_ANNC: shown before"), busy_name("MOVE_NAME_ANNC: side busy"),
    reduced("MOVE_NAME_ANNC: reduce_bog"), new_name("MOVE_NAME_ANNC: message"),
    taunt_bonus("BONUS_MESS: taunt (3x)"), unnamed_bonus("BONUS_MESS: no move name"),
    repeat_bonus("BONUS_MESS: move name shown before"), busy_bonus("BONUS_MESS: side busy"),
    queued_name("BONUS_MESS: move name after"), first("FIRSTATT_MESS"), reversal("DO_REVERSAL_MESS"),
    busy_reversal("CREATE_REVERSAL_MESS: side busy"), audited("DO_COMBO_MESS: first combo audit"),
    broken("DO_COMBO_MESS: combo broken"), small("DO_COMBO_MESS: under 2"), ultra("DO_COMBO_MESS: 10 or more"),
    extra("DO_COMBO_MESS: over 5, shown 2 more"), busy_combo("DO_COMBO_MESS: side busy"),
    shared_meter("DO_COMBO_MESS: rumble, player 2 clears player 1's meter");

struct Announcement {
    uint32_t image, side, number, depth;
    ProcessLocals saved() const { return {image, side, number, depth}; }
};

uint32_t occupied_word(uint32_t side) { return message.occupied + ((~side & 1u) << 4); }
bool occupied(gsp_t *c, uint32_t side) { return rd_word(c, occupied_word(side)) != 0; }

bool start_child(gsp_t *c, uint32_t owner, uint32_t id, uint32_t entry, const ProcessLocals &locals, unsigned depth = 0)
{
    return spawn_process(c, owner, id, entry, locals) ||
           create_child_with_diagnostics(c, owner, id, entry, locals, depth);
}

bool show_plate(gsp_t *c, uint32_t owner, const Announcement &plate, bool guitar, unsigned depth = 0)
{
    if (!start_child(c, owner, G::MESSAGE_PID, message.plate, plate.saved(), depth)) return false;
    if (!guitar) return true;
    const ActorFrame caller(c, owner, depth);
    return play_task_sound(c, 0xbb);
}

bool show_name(gsp_t *c, uint32_t owner, uint32_t side, uint32_t image)
{
    if (image != message.wind_image && (rd_word(c, message.no_debris) ||
        !(rd_long(c, message.side_options + side * 32) & G::MOVE_NAMES_ON))) {
        native::hit(names_off);
        return true;
    }
    native::hit(name_plate);
    return show_plate(c, owner, {image, side, 0, name_depth}, true, 1);
}

struct NameBit {
    uint32_t word, index;
};

NameBit name_bit(uint32_t number)
{
    const bool second_word = static_cast<int32_t>(number) >= 32;
    return {message.shown + 32 * second_word, number - (second_word ? 32u : 0u)};
}

bool claim_name(gsp_t *c, NameBit name)
{
    const auto prior = rd_long(c, name.word), bit = 1u << (name.index & 31);
    if (prior & bit) return false;
    wr_long(c, name.word, prior | bit);
    return true;
}

int announce_move_name(gsp_t *c)
{
    const auto [owner, request] = read_process_task(c);
    if (request.a10 != second_wind_name && rd_word(c, message.reduce_bog)) {
        native::hit(reduced);
        return die(c, message.die);
    }
    const auto side = fighter_word(c, request.a8, FighterWord::team);
    if (occupied(c, side)) {
        native::hit(busy_name);
        return die(c, message.die);
    }
    const auto name = name_bit(request.a10);
    if (request.a10 != second_wind_name && !claim_name(c, name)) native::hit(already_named);
    else {
        native::hit(new_name);
        if (!show_name(c, owner, side, rd_long(c, message.names + request.a10 * 32)))
            return finish_task_walk_carryover(c, 1, {name.index, {}});
    }
    return finish_task_walk_carryover(c, die(c, message.die), {name.index, {}});
}

int open_bonus(gsp_t *c, uint32_t owner, const Announcement &plate, bool taunt)
{
    if (occupied(c, plate.side)) {
        native::hit(busy_bonus);
        return die(c, message.die);
    }
    if (!show_plate(c, owner, plate, true)) return 1;
    return sleep_task(c, message.sleep, announcement_ticks, taunt ? message.taunt_wake : message.regular_wake, plate.saved());
}

int announce_risk(gsp_t *c)
{
    const auto [owner, request] = read_process_task(c);
    const auto fighter = request.a8, number = request.a10;
    const bool taunt = number && (static_cast<int32_t>(number) < 0 || (rd_word(c, fighter + P::RISK) & 0x8000));
    uint32_t follow_up = 0;
    WalkCarryover walk;
    if (!number) native::hit(unnamed_bonus);
    else if (taunt) native::hit(taunt_bonus);
    else {
        const auto name = name_bit(number);
        walk.movement = name.index;
        if (claim_name(c, name)) follow_up = rd_long(c, message.names + number * 32);
        else native::hit(repeat_bonus);
    }
    if (!taunt) wr_word(c, message.damage_multiple, 2);
    grant_award(c, fighter, G::HIGH_RISK_AWD, AwardScope::round);
    const Announcement plate{message.risk_image, fighter_word(c, fighter, FighterWord::team), 0, regular_depth};
    if (!reserve_presentation(c, owner, DelayedMoveName{follow_up}, 1))
        return finish_task_walk_carryover(c, 1, walk);
    if (!start_child(c, owner, 0, message.risk_voice, plate.saved()))
        return finish_task_walk_carryover(c, 1, walk);
    return finish_task_walk_carryover(c, open_bonus(c, owner, plate, taunt), walk);
}

int announce_first_attack(gsp_t *c)
{
    const auto [owner, request] = read_process_task(c);
    native::hit(first);
    if (!reserve_presentation(c, owner, DelayedMoveName{0}, 1)) return 1;
    return open_bonus(c, owner, {message.first_image, fighter_word(c, request.a10, FighterWord::team), 0, regular_depth}, false);
}

DelayedMoveName *pending_name(gsp_t *c, uint32_t owner, ProcessSlot &slot)
{
    return resume_presentation<DelayedMoveName>(c, owner, slot, 1,
        [](const PresentationWords &words) -> std::optional<DelayedMoveName> {
            const auto image = words[0];
            if (image && image < eq::sys::ROM) return std::nullopt;
            return DelayedMoveName{image};
        });
}

int show_multiplier(gsp_t *c, uint32_t multiple)
{
    const auto [owner, saved] = read_process_task(c);
    auto *slot = presentation_task(c, owner);
    if (!slot || !pending_name(c, owner, *slot)) return invalid_presentation(c);
    const Announcement plate{message.damage_image, saved.a9, multiple, multiplier_depth};
    if (!show_plate(c, owner, plate, false)) return 1;
    return sleep_task(c, message.sleep, announcement_ticks, message.name_wake, plate.saved());
}

int show_delayed_name(gsp_t *c)
{
    const auto [owner, saved] = read_process_task(c);
    auto *slot = presentation_task(c, owner);
    if (!slot) return invalid_presentation(c);
    const auto *pending = pending_name(c, owner, *slot);
    if (!pending) return invalid_presentation(c);
    const auto image = pending->image;
    finish_presentation(c, *slot, 1);
    if (image) {
        native::hit(queued_name);
        if (!show_name(c, owner, saved.a9, image)) return 1;
    }
    return die(c, message.die);
}

bool announce_reversal(gsp_t *c, uint32_t fighter, unsigned saved_slots)
{
    native::hit(reversal);
    grant_award(c, fighter, G::REVERSAL_AWD, AwardScope::round);
    if (!enqueue_voice_clip(c, 0x15c)) return false;
    auto saved = current_process_locals(c);
    saved.a8 = fighter;
    saved.a9 = fighter_word(c, fighter, FighterWord::team);
    return start_child(c, Process(c).base, G::MESSAGE_PID, message.reversal_task, saved, saved_slots);
}

int show_reversal_plate(gsp_t *c)
{
    const auto [owner, saved] = read_process_task(c);
    if (occupied(c, saved.a9)) native::hit(busy_reversal);
    else if (!show_plate(c, owner, {message.reversal_image, saved.a9, 0, regular_depth}, true)) return 1;
    return die(c, message.die);
}

bool finish_combo(gsp_t *c, uint32_t fighter)
{
    if (!rd_word(c, message.audited)) {
        native::hit(audited);
        increment_game_counter(c, eq::audit::AUD_COMBO, message.bad_audit);
        wr_word(c, message.audited, 1);
    }
    if (rd_long(c, fighter + P::STATUS_FLAGS) & (1u << P::B_COMBO_BROKEN)) {
        native::hit(broken);
        return true;
    }
    const auto count = rd_word(c, fighter + P::COMBO_COUNT) - 1;
    const auto side = fighter_word(c, fighter, FighterWord::team);
    if (static_cast<int32_t>(count) < 2) native::hit(small);
    else {
        const bool long_combo = count >= 10;
        if (long_combo) native::hit(ultra);
        grant_award(c, fighter, long_combo ? G::UCOMBOS_AWD : G::COMBOS_AWD, AwardScope::round);
        if (!play_task_sound(c, 0xba) || !enqueue_voice_clip(c, 0x1a4)) return false;
        auto display_count = count;
        if (count > 5) {
            native::hit(extra);
            display_count += 2;
        }
        if (occupied(c, side)) native::hit(busy_combo);
        else if (!show_plate(c, fighter, {message.combo_image, side, display_count, multiplier_depth}, false)) return false;
    }
    wr_word(c, fighter + P::COMBO_START, 0);
    const auto number = fighter_word(c, fighter, FighterWord::roster_slot);
    const bool shared = number == 1 && rd_word(c, message.rumble);
    if (shared) native::hit(shared_meter);
    reset_combo_display(c, shared ? 0 : side, shared ? 0 : number, fighter);
    return true;
}
} // namespace

bool combo_message(gsp_t *c) { return finish_combo(c, Process(c).base); }

bool show_hold_reversal(gsp_t *c) { return announce_reversal(c, c->r[A8], 0); }

bool show_move_reversal(gsp_t *c, uint32_t fighter)
{
    const bool direct = c->running_slice == GSP_DIRECT_TASK && can_create_process(c, message.reversal_task);
    return announce_reversal(c, fighter, direct ? 0 : 1);
}

void bind_combo_message(const Symbols &s)
{
    bind_combo_display(s);
    bind_award_icons(s);
    bind_sound_effects(s);
    bind_voice_queue(s);
    message.rumble = s("royal_rumble");
    message.occupied = s("MESSAGE_FLAGS");
    message.audited = s("combo_audit_done");
    message.combo_image = s("HITCOMBO");
    message.plate = s("SPECIAL_MESSAGE");
    message.bad_audit = s("BAD_AUD");
}

void bind_reversal_message(const Symbols &s)
{
    bind_award_icons(s);
    bind_voice_queue(s);
    bind_process_lists(s);
    message.reversal_task = s("CREATE_REVERSAL_MESS");
}

bool register_combat_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_message(s);
    bind_reversal_message(s);
    message.shown = s("message_flag");
    message.names = s("__blk375#message_tbl");
    message.side_options = s("p1powerup_request");
    message.no_debris = s("no_debris");
    message.reduce_bog = s("reduce_bog");
    message.damage_multiple = s("DAM_MULT");
    message.risk_image = s("HIGHRISK");
    message.damage_image = s("xDAMAGE");
    message.first_image = s("FIRSTATT");
    message.reversal_image = s("REVERS");
    message.wind_image = s("SECWND09");
    message.risk_voice = s("MAYBE_HIGH_RISK");
    message.sleep = s("PRCSLP");
    message.die = s("SUCIDE");
    message.taunt_wake = s("LIFEBAR::__blk375.tag.wake");
    message.regular_wake = s("LIFEBAR::__blk375.common.wake");
    message.name_wake = s("LIFEBAR::__blk375.inhere.wake");
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("is_there_one_already"), [](gsp_t *c) {
            auto &r = c->r;
            r[A1] = gsp_add(c, (~r[A9] & 1u) << 4, message.occupied, 0);
            set_result_flags(c, r[A0] = rd_word(c, r[A1]));
            return returns(c);
        }},
        {s("MOVE_NAME_ANNC"), announce_move_name}, {s("BONUS_MESS"), announce_risk}, {s("FIRSTATT_MESS"), announce_first_attack},
        {message.taunt_wake, [](gsp_t *c) { return show_multiplier(c, 4); }},
        {message.regular_wake, [](gsp_t *c) { return show_multiplier(c, 2); }}, {message.name_wake, show_delayed_name},
        {s("DO_REVERSAL_MESS"), [](gsp_t *c) { return show_hold_reversal(c) ? returns(c) : 1; }},
        {message.reversal_task, show_reversal_plate},
        {s("DO_COMBO_MESS"), [](gsp_t *c) { return combo_message(c) ? returns(c) : 1; }},
    };
    if (!error.empty()) return false;
    for (const auto &[address, entry] : entries) {
        if (register_native_entry(address, entry, "combat announcements")) continue;
        error = "cannot register combat announcements";
        return false;
    }
    return true;
}
} // namespace wwf::game
