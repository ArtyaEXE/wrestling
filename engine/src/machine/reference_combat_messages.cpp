// Register-facing combat messages for original-machine comparison.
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
struct {
    uint32_t rumble, message_flags, shown, move_names, powerups, no_debris, reduce_bog, damage_mult, combo_audited;
    uint32_t high_risk, damage, first_attack, reversal, combo, second_wind;
    uint32_t special_message, maybe_high_risk, reversal_message, bad_audit, prcslp, sucide;
    uint32_t tag_wake, common_wake, inhere_wake;
} a;

native::Probe p_names_off("DO_THIS_MESS: move names off"), p_this_mess("DO_THIS_MESS: message"),
    p_name_shown("MOVE_NAME_ANNC: shown before"), p_name_busy("MOVE_NAME_ANNC: side busy"),
    p_name_bog("MOVE_NAME_ANNC: reduce_bog"), p_name("MOVE_NAME_ANNC: message"),
    p_taunt("BONUS_MESS: taunt (3x)"), p_bonus_none("BONUS_MESS: no move name"),
    p_bonus_shown("BONUS_MESS: move name shown before"), p_bonus_busy("BONUS_MESS: side busy"),
    p_bonus_name("BONUS_MESS: move name after"), p_first("FIRSTATT_MESS"), p_reversal("DO_REVERSAL_MESS"),
    p_reversal_busy("CREATE_REVERSAL_MESS: side busy"), p_audit("DO_COMBO_MESS: first combo audit"),
    p_broken("DO_COMBO_MESS: combo broken"), p_low("DO_COMBO_MESS: under 2"), p_ultra("DO_COMBO_MESS: 10 or more"),
    p_more("DO_COMBO_MESS: over 5, shown 2 more"), p_combo_busy("DO_COMBO_MESS: side busy"),
    p_rumble("DO_COMBO_MESS: rumble, player 2 clears player 1's meter");

uint32_t my(gsp_t *c, uint32_t field) { return rd_word(c, c->r[A13] + field); }

// PUSHP / PULLP of one register: the process's own stack (A12, field 1).
void push_local(gsp_t *c, uint32_t value)
{
    c->r[A12] -= c->fs[1];
    gsp_st(c, c->r[A12], 1, value);
}
uint32_t pull_local(gsp_t *c)
{
    const auto value = gsp_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    set_result_flags(c, value);
    return value;
}


// is_there_one_already: a0 = the message flag of side a9's other plate (Z: none showing).
void message_showing(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_add(c, (~r[A9] & 1u) << 4, a.message_flags, 0);
    set_result_flags(c, r[A0] = rd_word(c, r[A1]));
}
bool showing(gsp_t *c)
{
    const Frame f(c);
    message_showing(c);
    return !c->z;
}

// CREATE MESSAGE_PID,SPECIAL_MESSAGE then the guitar (a0 = 0BBh, triple_sound) when `sound`.
bool special_message(gsp_t *c, bool sound)
{
    if (!create(c, G::MESSAGE_PID, a.special_message)) return false;
    return !sound || call_cpp<play_sound_effect>(c, {{A0, 0xBB}});
}

// SLEEP n: MOVI n,a0 / CALLA PRCSLP.
int sleep_for(gsp_t *c, uint32_t ticks, uint32_t wake)
{
    set_result_flags(c, ticks);
    return sleep(c, a.prcslp, ticks, wake);
}

// DO_THIS_MESS: message a8 on side a9 - unless the player turned move names off (or debris is off); the second
// wind always.
bool this_message(gsp_t *c)
{
    auto &r = c->r;
    if (gsp_sub(c, r[A8], a.second_wind, 0)) {
        set_result_flags(c, r[A14] = rd_word(c, a.no_debris));
        if (r[A14]) {
            native::hit(p_names_off);
            return true;
        }
        r[A0] = gsp_add(c, gsp_sll(c, r[A9], 5), a.powerups, 0);
        set_result_flags(c, r[A0] = rd_long(c, r[A0]));
        c->z = !((r[A0] >> G::MOVE_NAMES_ON_BIT) & 1);
        if (c->z) {
            native::hit(p_names_off);
            return true;
        }
    }
    native::hit(p_this_mess);
    r[A10] = 0;
    c->z = 1;
    r[A11] = 0x1805;
    return special_message(c, true);
}
bool this_message_call(gsp_t *c)
{
    const Frame f(c);
    return this_message(c);
}

// Message number `number`'s bit in message_flag (a2 the long, a3 the bit): Z when not shown yet.
void message_bit(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = rd_long(c, r[A2]);
    set_result_flags(c, r[A0]);
    c->z = !((r[A0] >> (r[A3] & 31)) & 1);
}
// The bit set (shown now).
void mark_shown(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_sll(c, 1, r[A3] & 31);
    r[A0] |= r[A1];
    c->z = r[A0] == 0;
    wr_long(c, r[A2], r[A0]);
}
// sll 5,a10 / addi #message_tbl,a10 / move *a10,REG,L
uint32_t message_image(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = gsp_add(c, gsp_sll(c, r[A10], 5), a.move_names, 0);
    const auto image = rd_long(c, r[A10]);
    set_result_flags(c, image);
    return image;
}

// MOVE_NAME_ANNC (process; a8 the wrestler, a10 the move's message): the move's name, the first time only.
int move_name(gsp_t *c)
{
    auto &r = c->r;
    if (gsp_sub(c, r[A10], 41, 0)) {
        set_result_flags(c, r[A14] = rd_word(c, a.reduce_bog));
        if (r[A14]) {
            native::hit(p_name_bog);
            return die(c, a.sucide);
        }
    }
    r[A9] = rd_word(c, r[A8] + P::PLYR_SIDE);
    if (showing(c)) {
        native::hit(p_name_busy);
        return die(c, a.sucide);
    }
    r[A3] = r[A10];
    r[A2] = a.shown;
    bool check = true;
    gsp_sub(c, r[A3], 32, 0);
    if (!(c->n ^ c->v)) {
        r[A2] = gsp_add(c, r[A2], 32, 0);
        r[A3] = gsp_sub(c, r[A3], 32, 0);
        check = gsp_sub(c, r[A3], 9, 0) != 0;  // the second wind (41) every time
    }
    if (check) {
        message_bit(c);
        if (!c->z) {
            native::hit(p_name_shown);
            return die(c, a.sucide);
        }
        mark_shown(c);
    }
    native::hit(p_name);
    r[A8] = message_image(c);
    if (!this_message_call(c)) return 1;
    return die(c, a.sucide);
}

// The high risk plate with its damage multiplier (#already of BONUS_MESS on): a14, the move name to show after
// (0: none), goes on the process stack.
int high_risk(gsp_t *c, bool taunt)
{
    auto &r = c->r;
    push_local(c, r[A14]);
    if (!taunt) wr_word(c, a.damage_mult, r[A1] = 2);
    if (!credit_wrestler(c, r[A8], G::HIGH_RISK_AWD, AwardScope::round)) return 1;
    r[A9] = rd_word(c, r[A8] + P::PLYR_SIDE);
    r[A8] = a.high_risk;
    r[A10] = 0;
    r[A11] = 0x1801;
    if (!create(c, 0, a.maybe_high_risk)) return 1;
    if (showing(c)) {
        native::hit(p_bonus_busy);
        return die(c, a.sucide);
    }
    if (!special_message(c, true)) return 1;
    return sleep_for(c, 50, taunt ? a.tag_wake : a.common_wake);
}

// #inhere: the damage multiplier (a10: 2 or 4) over the high risk plate.
int multiplier(gsp_t *c, uint32_t times)
{
    auto &r = c->r;
    r[A10] = times;
    r[A8] = a.damage;
    r[A11] = 0x1803;
    if (!special_message(c, false)) return 1;
    return sleep_for(c, 50, a.inhere_wake);
}

// BONUS_MESS (process; a8 the wrestler, a10 the move's message, negative for a taunt): high risk, 2x (a taunt 4x)
// damage, then the move name if it was not shown before.
int bonus_message(gsp_t *c)
{
    auto &r = c->r;
    r[A14] = 0;
    c->z = 1;
    set_result_flags(c, r[A10]);
    if (c->z) {
        native::hit(p_bonus_none);
        return high_risk(c, false);
    }
    bool taunt = c->n;
    if (!taunt) {
        r[A1] = rd_word(c, r[A8] + P::RISK);
        set_result_flags(c, r[A1]);
        c->z = !((r[A1] >> 15) & 1);
        taunt = !c->z;
    }
    if (taunt) {
        native::hit(p_taunt);
        return high_risk(c, true);
    }
    r[A3] = r[A10];
    r[A2] = a.shown;
    gsp_sub(c, r[A3], 32, 0);
    if (!(c->n ^ c->v)) {
        r[A2] = gsp_add(c, r[A2], 32, 0);
        r[A3] = gsp_sub(c, r[A3], 32, 0);
    }
    message_bit(c);
    if (!c->z) native::hit(p_bonus_shown);
    else {
        mark_shown(c);
        r[A14] = message_image(c);
    }
    return high_risk(c, false);
}

int bonus_after_name(gsp_t *c)
{
    auto &r = c->r;
    r[A8] = pull_local(c);
    if (c->z) return die(c, a.sucide);
    native::hit(p_bonus_name);
    if (!this_message_call(c)) return 1;
    return die(c, a.sucide);
}

// FIRSTATT_MESS (process; a10 the wrestler): "first attack", as BONUS_MESS's plate without its multiplier.
int first_attack(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_first);
    r[A0] = r[A10];
    r[A8] = a.first_attack;
    r[A9] = rd_word(c, r[A0] + P::PLYR_SIDE);
    r[A10] = 0;
    c->z = 1;
    push_local(c, r[A10]);
    r[A11] = 0x1801;
    if (showing(c)) {
        native::hit(p_bonus_busy);
        return die(c, a.sucide);
    }
    if (!special_message(c, true)) return 1;
    return sleep_for(c, 50, a.common_wake);
}

// DO_REVERSAL_MESS (a8 the wrestler): the award, the announcer, and the plate's process.
bool reversal(gsp_t *c, uint32_t fighter)
{
    auto &r = c->r;
    native::hit(p_reversal);
    if (!credit_wrestler(c, fighter, G::REVERSAL_AWD, AwardScope::round)) return false;
    if (!call_cpp<add_voice>(c, {{A0, 0x15C}})) return false;
    r[A9] = rd_word(c, fighter + P::PLYR_SIDE);
    return create(c, G::MESSAGE_PID, a.reversal_message);
}

int reversal_message(gsp_t *c)
{
    auto &r = c->r;
    if (showing(c)) {
        native::hit(p_reversal_busy);
        return die(c, a.sucide);
    }
    r[A8] = a.reversal;
    r[A10] = 0;
    c->z = 1;
    r[A11] = 0x1801;
    if (!special_message(c, true)) return 1;
    return die(c, a.sucide);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c) { return F(c) && !c->stop ? returns(c) : 1; }
} // namespace

// DO_COMBO_MESS (a13 the wrestler whose combo ended): the combo plate with its count (shown 2 more over 5), the
// award, the announcer; then his combo meter goes empty (in the rumble player 2 empties player 1's).
bool combo_message(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A0] = rd_word(c, a.combo_audited));
    if (!r[A0]) {
        native::hit(p_audit);
        increment_game_counter(c, eq::audit::AUD_COMBO, a.bad_audit);
        wr_word(c, a.combo_audited, r[A0] = 1);
    }
    r[A14] = rd_long(c, r[A13] + P::STATUS_FLAGS);
    set_result_flags(c, r[A14]);
    c->z = !((r[A14] >> P::B_COMBO_BROKEN) & 1);
    if (!c->z) {
        native::hit(p_broken);
        return true;
    }
    r[A9] = my(c, P::PLYRNUM);
    r[A8] = a.combo;
    r[A10] = gsp_sub(c, my(c, P::COMBO_COUNT), 1, 0);
    gsp_sub(c, r[A10], 2, 0);
    if (c->n ^ c->v) native::hit(p_low);
    else {
        gsp_sub(c, r[A10], 10, 0);
        const bool ultra = !(c->n ^ c->v);
        if (ultra) native::hit(p_ultra);
        if (!credit_wrestler(c, r[A13], ultra ? G::UCOMBOS_AWD : G::COMBOS_AWD, AwardScope::round)) return false;
        if (!call_cpp<play_sound_effect>(c, {{A0, 0xBA}}) || !call_cpp<add_voice>(c, {{A0, 0x1A4}})) return false;
        gsp_sub(c, r[A10], 5, 0);
        if (!((c->n ^ c->v) || c->z)) {
            native::hit(p_more);
            r[A10] = gsp_add(c, r[A10], 2, 0);
        }
        r[A11] = 0x1803;
        r[A9] = my(c, P::PLYR_SIDE);
        if (showing(c)) native::hit(p_combo_busy);
        else if (!special_message(c, false)) return false;
    }
    wr_word(c, r[A13] + P::COMBO_START, r[A0] = 0);
    r[A1] = my(c, P::PLYR_SIDE);
    r[A11] = my(c, P::PLYRNUM);
    if (!gsp_sub(c, r[A11], 1, 0)) {
        set_result_flags(c, r[A14] = rd_word(c, a.rumble));
        if (r[A14]) {
            native::hit(p_rumble);
            r[A1] = 0;
            r[A11] = 0;
            c->z = 1;
        }
    }
    return clear_combo_from_registers(c);
}

void bind_combo_message(const Symbols &s)
{
    bind_combo_display(s);
    bind_award_icons(s);
    bind_sound_effects(s);
    bind_voice_queue(s);
    a.rumble = s("royal_rumble");
    a.message_flags = s("MESSAGE_FLAGS");
    a.combo_audited = s("combo_audit_done");
    a.combo = s("HITCOMBO");
    a.special_message = s("SPECIAL_MESSAGE");
    a.bad_audit = s("BAD_AUD");
}

bool show_hold_reversal(gsp_t *c) { return reversal(c, c->r[A8]); }

bool show_move_reversal(gsp_t *c, uint32_t fighter)
{
    if (c->running_slice == GSP_DIRECT_TASK && can_create_process(c, a.reversal_message)) return reversal(c, fighter);
    return call_cpp<show_hold_reversal>(c);
}

void bind_reversal_message(const Symbols &s)
{
    bind_award_icons(s);
    bind_voice_queue(s);
    bind_process_lists(s);
    a.reversal_message = s("CREATE_REVERSAL_MESS");
}

bool register_combat_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_message(s);
    bind_reversal_message(s);

    a.shown = s("message_flag");
    a.move_names = s("__blk375#message_tbl");
    a.powerups = s("p1powerup_request");
    a.no_debris = s("no_debris");
    a.reduce_bog = s("reduce_bog");
    a.damage_mult = s("DAM_MULT");
    a.high_risk = s("HIGHRISK");
    a.damage = s("xDAMAGE");
    a.first_attack = s("FIRSTATT");
    a.reversal = s("REVERS");
    a.second_wind = s("SECWND09");
    a.maybe_high_risk = s("MAYBE_HIGH_RISK");
    a.prcslp = s("PRCSLP");
    a.sucide = s("SUCIDE");
    a.tag_wake = s("LIFEBAR::__blk375.tag.wake");
    a.common_wake = s("LIFEBAR::__blk375.common.wake");
    a.inhere_wake = s("LIFEBAR::__blk375.inhere.wake");
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"is_there_one_already", [](gsp_t *c) { message_showing(c); return returns(c); }},
        {"MOVE_NAME_ANNC", move_name},
        {"BONUS_MESS", bonus_message},
        {"FIRSTATT_MESS", first_attack},
        {"LIFEBAR::__blk375.tag.wake", [](gsp_t *c) { return multiplier(c, 4); }},
        {"LIFEBAR::__blk375.common.wake", [](gsp_t *c) { return multiplier(c, 2); }},
        {"LIFEBAR::__blk375.inhere.wake", bonus_after_name},
        {"DO_REVERSAL_MESS", entry<show_hold_reversal>},
        {"CREATE_REVERSAL_MESS", reversal_message},
        {"DO_COMBO_MESS", entry<combo_message>},
    };
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
