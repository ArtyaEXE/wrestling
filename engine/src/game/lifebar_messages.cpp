// LIFEBAR.ASM: the life data a match and a round start with, the combo meter's size, and the messages that slide in
// over a side's meters - move names, high risk and its damage multiplier, reversals, combos.
#include "game/palette.h"
#include "game/announcer_queue.h"
#include "game/cmos.h"
#include "game/lifebar.h"
#include "game/award_icons.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace G = eq::game;
namespace L = eq::lifebar_asm;
namespace P = eq::plyr;
namespace S = eq::sys;
constexpr uint32_t PLT_TURBO = 0x20;      // LIFEBAR.ASM: PLT_CLIFE+10h
constexpr uint32_t TURBO_MAX = 84u << 8;  // LIFEBAR.ASM

struct {
    uint32_t life, speed, timers, meters, names, rumble, p1rounds, p2rounds, red_bar, super_palette, size_bars,
        flash_flags;
    uint32_t message_flags, shown, move_names, powerups, no_debris, reduce_bog, damage_mult, combo_audited;
    uint32_t high_risk, damage, first_attack, reversal, combo, second_wind;
    uint32_t special_message, maybe_high_risk, reversal_message, bad_audit, prcslp,
        sucide;
    uint32_t tag_wake, common_wake, inhere_wake, prclsp_loop;
} a;

native::Probe p_speed_bad("init_life_data: speed adjustment out of range"),
    p_name_left("init_wres_life_data: left name"), p_name_right("init_wres_life_data: right name"),
    p_red_left("init_rnd_life_data: left bar red"), p_red_right("init_rnd_life_data: right bar red"),
    p_names_off("DO_THIS_MESS: move names off"), p_this_mess("DO_THIS_MESS: message"),
    p_name_shown("MOVE_NAME_ANNC: shown before"), p_name_busy("MOVE_NAME_ANNC: side busy"),
    p_name_bog("MOVE_NAME_ANNC: reduce_bog"), p_name("MOVE_NAME_ANNC: message"),
    p_taunt("BONUS_MESS: taunt (3x)"), p_bonus_none("BONUS_MESS: no move name"),
    p_bonus_shown("BONUS_MESS: move name shown before"), p_bonus_busy("BONUS_MESS: side busy"),
    p_bonus_name("BONUS_MESS: move name after"), p_first("FIRSTATT_MESS"), p_reversal("DO_REVERSAL_MESS"),
    p_reversal_busy("CREATE_REVERSAL_MESS: side busy"), p_audit("DO_COMBO_MESS: first combo audit"),
    p_broken("DO_COMBO_MESS: combo broken"), p_low("DO_COMBO_MESS: under 2"), p_ultra("DO_COMBO_MESS: 10 or more"),
    p_more("DO_COMBO_MESS: over 5, shown 2 more"), p_combo_busy("DO_COMBO_MESS: side busy"),
    p_rumble("DO_COMBO_MESS: rumble, player 2 clears player 1's meter"), p_halve("halve_combo_meter");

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

// draw_combo_meter: combo bar a8 at size a2 (life data a5, side a1); stops its flashing.
bool draw_combo(gsp_t *c)
{
    auto &r = c->r;
    wr_word(c, r[A5] + L::PLT_COMBO_SIZE, r[A2]);
    r[A2] = gsp_add(c, gsp_sll(c, r[A2], 5), a.size_bars, 0);
    r[A0] = rd_long(c, r[A2]);
    set_result_flags(c, r[A0]);
    wr_long(c, r[A8] + D::ODOFF, rd_long(c, r[A0] + S::IANIOFF));
    wr_long(c, r[A8] + D::OSAG, rd_long(c, r[A0] + S::ISAG));
    wr_long(c, r[A8] + D::OSIZE, rd_long(c, r[A0] + S::ISIZEX));
    const auto a0 = r[A0], a1 = r[A1];
    r[SP] -= 64;  // PUSH a0,a1
    r[A0] = gsp_add(c, gsp_sll(c, r[A1], 4), a.flash_flags, 0);
    r[A2] = 0;
    c->z = 1;
    wr_word(c, r[A0], 0);
    r[A1] = gsp_add(c, r[A1], G::FLASH_COMBO_PID, 0);
    r[A0] = r[A1];
    r[A1] = 0xFFFFFFFFu;
    set_result_flags(c, r[A1]);
    const bool ok = call_cpp<remove_masked_processes>(c);
    r[SP] += 64;
    r[A1] = a1;
    r[A0] = a0;
    if (!ok) return false;
    r[A1] = gsp_sll(c, r[A1], D::B_FLIPH);
    r[A14] = rd_word(c, r[A0] + S::ICTRL) | r[A1] | 0x8000u | S::DMAWNZ;
    c->z = r[A14] == 0;
    wr_word(c, r[A8] + D::OCTRL, r[A14]);
    if (!call_cpp<get_foreground_palette>(c, {{A0, a.super_palette}})) return false;
    wr_word(c, r[A8] + D::OPAL, r[A0]);
    return true;
}

// zero_combo_meter: side a1's combo bar (life data of player a11) empty.
bool zero_combo(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = gsp_add(c, r[A1] * L::MD_SIZE, a.meters, 0);
    r[A8] = rd_long(c, r[A9] + L::MD_COMBO);
    r[A5] = gsp_add(c, gsp_sll(c, r[A11], 6), a.life, 0);
    r[A2] = 0;
    c->z = 1;
    return draw_combo(c);
}

bool clear_combo(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = my(c, P::PLYR_SIDE);
    set_result_flags(c, r[A11] = my(c, P::PLYRNUM));
    return zero_combo(c);
}

bool halve_combo(gsp_t *c)
{
    auto &r = c->r;
    native::hit(p_halve);
    r[A1] = my(c, P::PLYR_SIDE);
    r[A11] = my(c, P::PLYRNUM);
    r[A9] = gsp_add(c, r[A1] * L::MD_SIZE, a.meters, 0);
    r[A8] = rd_long(c, r[A9] + L::MD_COMBO);
    r[A5] = gsp_add(c, gsp_sll(c, r[A11], 6), a.life, 0);
    r[A2] = 10;
    return draw_combo(c);
}


// init_life_data: the damage speed from the game's setting (1-5, else 3), everyone's life and turbo full.
bool init_life(gsp_t *c)
{
    auto &r = c->r;
    if (!call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJSPEED}})) return false;
    gsp_sub(c, r[A0], 1, 0);
    bool bad = c->n ^ c->v;
    if (!bad) {
        gsp_sub(c, r[A0], 5, 0);
        bad = !((c->n ^ c->v) || c->z);
    }
    if (bad) {
        native::hit(p_speed_bad);
        set_result_flags(c, r[A0] = 3);
    }
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 5), a.timers - 0x20, 0);
    r[A1] = rd_long(c, r[A0]);
    wr_long(c, a.speed, r[A1]);
    r[A1] = a.life;
    r[A2] = L::LIFE_MAX;
    r[A3] = TURBO_MAX;
    r[A4] = 0;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
        wr_word(c, r[A1] + PLT_TURBO, r[A3]);
        wr_word(c, r[A1] + L::PLT_CLIFE, r[A4]);
        wr_word(c, r[A1] + L::PLT_COMBO_SIZE, r[A4]);
        r[A1] = gsp_add(c, r[A1], L::PLT_SIZE, 0);
    }
    return true;
}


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
    return zero_combo(c);
}

// init_wres_life_data (a13, a wrestler coming in): his life, turbo and combo; his name on a meter aimed at him.
bool init_wrestler_life(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = gsp_add(c, gsp_sll(c, my(c, P::PLYRNUM), 6), a.life, 0);
    r[A2] = L::LIFE_MAX;
    r[A3] = TURBO_MAX;
    r[A4] = 0;
    wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
    wr_word(c, r[A1] + PLT_TURBO, r[A3]);
    wr_word(c, r[A1] + L::PLT_CLIFE, r[A2]);
    wr_word(c, r[A1] + L::PLT_COMBO_SIZE, r[A4]);
    r[A1] = my(c, P::PLYRNUM);
    r[A5] = a.meters;
    r[A14] = rd_word(c, r[A5] + L::MD_LINK);
    if (gsp_sub(c, r[A14], r[A1], 0)) {
        r[A5] = gsp_add(c, r[A5], L::MD_SIZE, 0);
        r[A14] = rd_word(c, r[A5] + L::MD_LINK);
        if (gsp_sub(c, r[A14], r[A1], 0)) return true;
        native::hit(p_name_right);
    } else
        native::hit(p_name_left);
    r[A1] = gsp_add(c, gsp_sll(c, r[A1], 5), a.names, 0);
    r[A0] = rd_long(c, r[A1]);
    r[A8] = rd_long(c, r[A5] + L::MD_NAME);
    return call_cpp<replace_sprite_image>(c);
}

// init_rnd_life_data: life full again; the bar of a side that has won a round red.
bool init_round_life(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = a.life;
    r[A2] = L::LIFE_MAX;
    for (r[A0] = G::NUM_WRES; r[A0]; --r[A0]) {
        wr_word(c, r[A1] + L::PLT_LIFE, r[A2]);
        wr_word(c, r[A1] + L::PLT_CLIFE, r[A2]);
        r[A1] = gsp_add(c, r[A1], L::PLT_SIZE, 0);
    }
    if (!call_cpp<get_foreground_palette>(c, {{A0, a.red_bar}})) return false;
    r[A1] = a.meters;
    for (const auto rounds : {a.p2rounds, a.p1rounds}) {
        set_result_flags(c, r[A14] = rd_word(c, rounds));
        if (r[A14]) {
            native::hit(rounds == a.p2rounds ? p_red_left : p_red_right);
            r[A8] = rd_long(c, r[A1] + L::MD_LIFE);
            wr_word(c, r[A8] + D::OPAL, r[A0]);
        }
        if (rounds == a.p2rounds) r[A1] = gsp_add(c, r[A1], L::MD_SIZE, 0);
    }
    return true;
}

namespace {
// clear_lifebar (a13): his life gone, the meter redrawn.
bool clear_life(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = gsp_add(c, gsp_sll(c, my(c, P::PLYRNUM), 6), a.life, 0);
    r[A14] = 0;
    c->z = 1;
    wr_word(c, r[A0] + L::PLT_LIFE, 0);
    r[A0] = my(c, P::PLYR_SIDE);
    return call_cpp<update_health_sprite>(c);
}

// ---- CREATE_TIMEOUT, CREATE_DISQUAL: the banner rises, flashes four times and stays until the next round ----

struct {
    uint32_t image[2], dissolve[2], flash[2], made[2], after_flash[2], start_wake[2];
    uint32_t copy_up, move_up, match_time, deleted, stopped_wake, look_wake;
} b;  // [0] time out, [1] disqualification
native::Probe p_banner("banner: rises"), p_banner_flash("banner: flash"), p_banner_next_round("banner: next round"),
    p_banner_wait("banner: waits for the next round"), p_banner_gone("banner: removed");

// BEGINOBJ / DELOBJA8 log their caller's address: the original's return is on the stack while they run.
bool begin_object_from(gsp_t *c, uint32_t back)
{
    gsp_push(c, back);
    const bool ok = begin_object(c);
    gsp_pop(c);
    return ok;
}

int banner_gone(gsp_t *c)
{
    native::hit(p_banner_gone);
    gsp_push(c, b.deleted);
    const bool ok = delete_object(c, c->r[A8]);
    gsp_pop(c);
    return ok ? die(c, a.sucide) : 1;
}

bool next_round(gsp_t *c)
{
    auto &r = c->r;
    set_result_flags(c, r[A0] = rd_long(c, b.match_time));
    return !gsp_sub(c, r[A0], 0x90009, 0);
}

// LOOK_FOR_IT: every 2 ticks, a9 times, until the clock is reset for the next round.
int look_for_round(gsp_t *c)
{
    native::hit(p_banner_wait);
    return sleep_for(c, 2, b.look_wake);
}
int banner_look(gsp_t *c)
{
    if (next_round(c)) {
        native::hit(p_banner_next_round);
        return banner_gone(c);
    }
    if (--c->r[A9]) return look_for_round(c);
    return banner_gone(c);
}

// LOOP_TIMEOUT / LOOP_DISQUAL: PUSHP a4, the flash animation (setup_back_anim, JSRP ANIM_CROWD).
int banner_flash(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    native::hit(p_banner_flash);
    push_local(c, r[A4]);
    r[A1] = b.flash[kind];
    {
        const Frame f(c);
        if (!setup_crowd_animation(c, b.flash[kind])) return 1;
    }
    gsp_add(c, b.after_flash[kind] - 0x60, 0x60, 0);
    return start_crowd_animation(c, b.after_flash[kind]);
}

// The banner stops; the effects die (KILALL FX_PID).
int banner_stopped(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    r[A0] = 0;
    c->z = 1;
    wr_long(c, r[A8] + D::OYVEL, 0);
    r[A0] = G::FX_PID;
    r[A1] = 0;
    set_result_flags(c, r[A1] = ~r[A1]);
    if (!call_cpp<remove_masked_processes>(c)) return 1;
    if (kind == 0) return sleep_for(c, 10, b.stopped_wake);
    r[A4] = 4;
    return banner_flash(c, kind);
}

// CREATE_TIMEOUT / CREATE_DISQUAL (process): the sound, the banner object moving up with its dissolving copy (the
// time out's carried up by HAVE_TO_MOVE_IT_TO too).
int banner(gsp_t *c, unsigned kind)
{
    auto &r = c->r;
    native::hit(p_banner);
    if (!call_cpp<play_sound_effect>(c, {{A0, 0xC4}})) return 1;
    r[A0] = 0x00C80000u;  // [200,0]
    r[A1] = 0x012C0000u;  // [300,0]
    r[A2] = b.image[kind];
    r[A3] = 0x1799;
    r[A4] = S::DMAWNZ | D::M_3D | D::M_SCRNREL;
    r[A5] = r[A6] = r[A7] = 0;
    c->z = 1;
    if (!begin_object_from(c, b.made[kind])) return 1;
    r[A0] = gsp_sub(c, 0, 0x00040000u, 0);  // MOVI YSPEED / NEG
    wr_long(c, r[A8] + D::OYVEL, r[A0]);
    r[A9] = b.dissolve[kind];
    r[A11] = 12;
    r[A10] = b.image[kind];
    if (!create(c, G::FX_PID, b.copy_up)) return 1;
    if (kind == 0 && !create(c, G::FX_PID, b.move_up)) return 1;
    return sleep_for(c, 50, b.start_wake[kind]);
}

// HAVE_TO_MOVE_IT_TO (process, a8 the object): its y velocity added every tick (SLOOP 1).
int move_up(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_long(c, r[A8] + D::OYVEL);
    r[A2] = gsp_add(c, rd_long(c, r[A8] + D::OYVAL), r[A1], 0);
    wr_long(c, r[A8] + D::OYVAL, r[A2]);
    return sleep(c, LoopSleep{a.prclsp_loop}, 1, b.move_up);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
}  // namespace

// JRUC LOOK_FOR_IT (a9 set): CREATE_PERFECT and CREATE_DOUBLE end as the banners do.
bool clear_wrestler_combo(gsp_t *c) { return clear_combo(c); }

int look_for_next_round(gsp_t *c) { return look_for_round(c); }

// The end of a banner's flash (ANIM_CROWD's RETP): PULLP a4, four flashes unless the next round has begun, then
// LOOK_FOR_IT with a9 = 110-(3*18).
bool resume_banner(gsp_t *c, uint32_t parent)
{
    auto &r = c->r;
    unsigned kind = 0;
    if (!b.after_flash[0]) return false;
    if (parent == b.after_flash[1]) kind = 1;
    else if (parent != b.after_flash[0]) return false;
    if (next_round(c)) {
        native::hit(p_banner_next_round);
        banner_gone(c);
        return true;
    }
    r[A4] = pull_local(c);
    if (--r[A4]) {
        banner_flash(c, kind);
        return true;
    }
    set_result_flags(c, r[A9] = 110 - 3 * 18);
    look_for_round(c);
    return true;
}

bool initialize_match_health(gsp_t *c) { return init_life(c); }
bool clear_wrestler_lifebar(gsp_t *c) { return clear_life(c); }

void bind_starting_health(const Symbols &s)
{
    a.life = s("life_data");
    a.speed = s("speed_adjustment");
    a.timers = s("__blk201#timer_table");
}

void bind_round_life(const Symbols &s)
{
    bind_palette_allocation(s);
    bind_starting_health(s);
    a.meters = s("meter_data");
    a.p1rounds = s("p1rounds");
    a.p2rounds = s("p2rounds");
    a.red_bar = s("FYL2RD_P");
}

void bind_combo_message(const Symbols &s)
{
    bind_process_lists(s);
    bind_round_life(s);
    bind_award_icons(s);
    bind_sound_effects(s);
    bind_voice_queue(s);
    a.rumble = s("royal_rumble");
    a.super_palette = s("SUPER_P");
    a.size_bars = s("WHICH_SIZE_BAR");
    a.flash_flags = s("COMBO_FLASH_FLAG");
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

void bind_wrestler_life(const Symbols &s)
{
    a.life = s("life_data");
    a.meters = s("meter_data");
    a.names = s("LIFEBAR::name_tbl");
    bind_image_change(s);
}

bool register_lifebar_messages(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_combo_message(s);
    bind_wrestler_life(s);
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
    a.prclsp_loop = s("PRCLSP");
    b = {{s("TIMEEX09"), s("DISQUA09")},
         {s("TIMEOUT_DISSOLVE_ANIM"), s("DISQUAL_DISSOLVE_ANIM")},
         {s("TIMEOUT_FLASH_ANIM"), s("DISQUAL_FLASH_ANIM")},
         {s("LIFEBAR::CREATE_TIMEOUT.after_beginobj"), s("LIFEBAR::CREATE_DISQUAL.after_beginobj")},
         {s("LIFEBAR::LOOP_TIMEOUT.after_anim_crowd"), s("LIFEBAR::LOOP_DISQUAL.after_anim_crowd")},
         {s("LIFEBAR::CREATE_TIMEOUT.wake1"), s("LIFEBAR::CREATE_DISQUAL.wake")},
         s("COPY_OBJ_AND_MOVE_UP"),
         s("HAVE_TO_MOVE_IT_TO"),
         s("match_time"),
         s("LIFEBAR::JUMP_OUT.after_delobja8"),
         s("LIFEBAR::CREATE_TIMEOUT.wake2"),
         s("LIFEBAR::LOOK_FOR_IT.wake")};
    if (!error.empty()) return false;
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"init_life_data", entry<init_life>},
        {"init_wres_life_data", entry<init_wrestler_life>},
        {"init_rnd_life_data", entry<init_round_life>},
        {"clear_lifebar", entry<clear_life>},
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
        {"zero_combo_meter", entry<zero_combo>},
        {"draw_combo_meter", entry<draw_combo>},
        {"clear_combo_meter", entry<clear_combo>},
        {"halve_combo_meter", entry<halve_combo>},
        {"CREATE_TIMEOUT", [](gsp_t *c) { return banner(c, 0); }},
        {"CREATE_DISQUAL", [](gsp_t *c) { return banner(c, 1); }},
        {"LIFEBAR::CREATE_TIMEOUT.wake1", [](gsp_t *c) { return banner_stopped(c, 0); }},
        {"LIFEBAR::CREATE_DISQUAL.wake", [](gsp_t *c) { return banner_stopped(c, 1); }},
        {"LIFEBAR::CREATE_TIMEOUT.wake2", [](gsp_t *c) { c->r[A4] = 4; return banner_flash(c, 0); }},
        {"LIFEBAR::LOOK_FOR_IT.wake", banner_look},
        {"HAVE_TO_MOVE_IT_TO", move_up},
    };
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!gsp_native_register_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
}  // namespace wwf::game
