// The two headhold combo processes in each wrestler module. A8 is the wrestler
// and A11 is the shared input deadline. Both survive calls to PRCSLP.
#include "game/hold_combos.h"
#include "game/announcer_queue.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "xlat/eq.h"

#include <array>

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace S = eq::sound_h;

enum class Style { standard, stop_first, razor, taker, arm_break };
enum Wake { mode, first_toward, second_toward, button, recovery, arm_recovery, wake_count };
struct Combo {
    const char *entry_name, *animation_name;
    uint32_t button_value, ignored;
    Style style;
    uint32_t wrestler_sound, sound1, sound2;
    const char *wake_names[wake_count];
    uint32_t animation, wakes[wake_count];
};

Combo combos[] = {
    {"bam_hdhold_combo1", "bam_combo_knees_anim", G::B_SPUNCH, G::J_ALL, Style::standard, S::W_BAMBAM, S::UPRCUT_T1, S::UPRCUT_T2,
     {"BAM::__blk227.lp0.wake", "BAM::lp?229.wake", "BAM::lp?231.wake", "BAM::lp?233.wake", "BAM::DONE2?236.wake"}},
    {"bam_hdhold_combo2", "bam_combo_punch_anim", G::B_PUNCH, G::J_ALL, Style::standard, S::W_BAMBAM, S::UPRCUT_T1, S::UPRCUT_T2,
     {"BAM::__blk238.lp0.wake", "BAM::lp?240.wake", "BAM::lp?242.wake", "BAM::lp?244.wake", "BAM::DONE2?247.wake"}},
    {"hrt_hdhold_combo1", "hrt_combo_punch_anim", G::B_PUNCH, G::J_ALL, Style::standard, 0, 0, 0,
     {"BRET::__blk216.lp0.wake", "BRET::lp?218.wake", "BRET::lp?220.wake", "BRET::lp?222.wake", "BRET::__blk216.slam.wake"}},
    {"hrt_hdhold_combo2", "hrt_combo_kick_anim", G::B_SKICK, G::J_DOWN_TOWARD | G::J_UP_TOWARD, Style::standard, 0, 0, 0,
     {"BRET::__blk226.lp0.wake", "BRET::lp?228.wake", "BRET::lp?230.wake", "BRET::lp?232.wake", "BRET::__blk226.slam.wake"}},
    {"dnk_hdhold_combo1", "dnk_combo_uppercut_to_head_anim", G::B_SPUNCH, G::J_ALL, Style::standard, 0, 0, 0,
     {"DOINK::__blk230.lp0.wake", "DOINK::lp?232.wake", "DOINK::lp?234.wake", "DOINK::lp?236.wake", "DOINK::__blk230.slam.wake"}},
    {"dnk_hdhold_combo2", "dnk_4_combo_kick_anim", G::B_SKICK, G::J_ALL, Style::stop_first, 0, 0, 0,
     {"DOINK::__blk240.lp0.wake", "DOINK::lp?242.wake", "DOINK::lp?244.wake", "DOINK::lp?246.wake", "DOINK::__blk240.slam.wake"}},
    {"lex_hdhold_combo1", "lex_combo_punch_anim", G::B_SKICK, G::J_ALL, Style::standard, S::W_LUGER, S::UPRCUT_T1, S::UPRCUT_T2,
     {"LEX::__blk254.lp0.wake", "LEX::lp?256.wake", "LEX::lp?258.wake", "LEX::lp?260.wake", "LEX::DONE2?263.wake"}},
    {"lex_hdhold_combo2", "lex_combo_kick_anim", G::B_KICK, G::J_ALL, Style::standard, S::W_LUGER, S::UPRCUT_T1, S::UPRCUT_T2,
     {"LEX::__blk265.lp0.wake", "LEX::lp?267.wake", "LEX::lp?269.wake", "LEX::lp?271.wake", "LEX::DONE2?274.wake"}},
    {"rzr_hdhold_combo1", "rzr_combo_punch_anim", G::B_SPUNCH, G::J_ALL, Style::razor, 0, 0, 0,
     {"RAZOR::__blk254.lp0.wake", "RAZOR::lp?256.wake", "RAZOR::lp?258.wake", "RAZOR::lp?260.wake", "RAZOR::__blk254.slam.wake"}},
    {"rzr_hdhold_combo2", "rzr_combo_kick_anim", G::B_KICK, G::J_ALL, Style::razor, 0, 0, 0,
     {"RAZOR::__blk263.lp0.wake", "RAZOR::lp?265.wake", "RAZOR::lp?267.wake", "RAZOR::lp?269.wake", "RAZOR::__blk263.slam.wake"}},
    {"shn_hdhold_combo1", "shn_combo_kick_anim", G::B_PUNCH, G::J_ALL, Style::arm_break, S::W_SHAWN, S::KICK_T1, S::KICK_T2,
     {"SHAWN::__blk314.lp0.wake", "SHAWN::lp?316.wake", "SHAWN::lp?318.wake", "SHAWN::lp?320.wake", "SHAWN::DONE2?323.wake", "SHAWN::DONE2?328.wake"}},
    {"shn_hdhold_combo2", "shn_combo_punch_anim", G::B_KICK, G::J_ALL, Style::standard, S::W_SHAWN, S::KICK_T1, S::KICK_T2,
     {"SHAWN::__blk330.lp0.wake", "SHAWN::lp?332.wake", "SHAWN::lp?334.wake", "SHAWN::lp?336.wake", "SHAWN::DONE2?339.wake"}},
    {"und_hdhold_combo1", "und_combo_punch_anim", G::B_SKICK, G::J_ALL, Style::taker, 0, 0, 0,
     {"TAKER::__blk319.lp0.wake", "TAKER::lp?321.wake", "TAKER::lp?323.wake", "TAKER::lp?325.wake", "TAKER::__blk319.slam.wake"}},
    {"und_hdhold_combo2", "und_combo_kick_anim", G::B_KICK, G::J_ALL, Style::taker, 0, 0, 0,
     {"TAKER::__blk329.lp0.wake", "TAKER::lp?331.wake", "TAKER::lp?333.wake", "TAKER::lp?335.wake", "TAKER::__blk329.slam.wake"}},
    {"yok_hdhold_combo1", "yok_combo_jabs_anim", G::B_SPUNCH, G::J_ALL, Style::standard, S::W_YOKO, S::UPRCUT_T1, S::UPRCUT_T2,
     {"YOKO::__blk246.lp0.wake", "YOKO::lp?248.wake", "YOKO::lp?250.wake", "YOKO::lp?252.wake", "YOKO::DONE2?255.wake"}},
    {"yok_hdhold_combo2", "yok_combo_kick_anim", G::B_PUNCH, G::J_ALL, Style::standard, S::W_YOKO, S::UPRCUT_T1, S::UPRCUT_T2,
     {"YOKO::__blk257.lp0.wake", "YOKO::lp?259.wake", "YOKO::lp?261.wake", "YOKO::lp?263.wake", "YOKO::DONE2?266.wake"}},
};

uint32_t prcslp, sliding_choke, break_arm, reversal, reversal_message, bonus_message;
native::Probe waiting("hold combo: waiting for input"), timeout("hold combo: deadline expired"),
    busy("hold combo: special already queued"), wrong("hold combo: wrong input"),
    accepted("hold combo: accepted input"), queued("hold combo: queued attack"),
    arm("hold combo: arm break");

uint32_t load_word(gsp_t *c, uint32_t field, Reg reg)
{
    const auto value = rd_word(c, c->r[A8] + field);
    c->r[reg] = value;
    set_result_flags(c, value);
    return value;
}

bool can_combo(gsp_t *c)
{
    const Frame frame(c);
    check_combo_meter(c);
    return !(c->n ^ c->v);
}

bool in_headhold(gsp_t *c, bool either_role)
{
    const auto value = load_word(c, P::PLYRMODE, A0);
    if (!gsp_sub(c, value, P::MODE_HEADHOLD, 0)) return true;
    return either_role && !gsp_sub(c, value, P::MODE_HEADHELD, 0);
}

int wait_for_mode(gsp_t *c, const Combo &move)
{
    return sleep(c, prcslp, 1, move.wakes[mode]);
}

int check_mode(gsp_t *c, const Combo &move)
{
    const bool shawn_arm = move.style == Style::arm_break;
    if (!in_headhold(c, shawn_arm) || (!shawn_arm && !can_combo(c))) return wait_for_mode(c, move);
    c->r[A11] = 0; // First input has the original wrapping countdown.
    c->z = 1;
    return sleep(c, prcslp, 1, move.wakes[first_toward]);
}

void smart_target(gsp_t *c, uint32_t source)
{
    auto &flags = c->r[A14];
    flags = load_word(c, P::STATUS_FLAGS, A14) | P::M_SMART_ATTACK;
    c->z = flags == 0;
    wr_word(c, c->r[A8] + P::STATUS_FLAGS, flags);
    wr_long(c, c->r[A8] + P::SMART_TARGET, rd_long(c, c->r[A8] + source));
}

int finish_input(gsp_t *c, const Combo &move)
{
    const bool try_arm = move.style == Style::arm_break && !can_combo(c);
    if (move.style == Style::taker) {
        c->r[A0] = rd_long(c, c->r[A8] + P::ANIBASE);
        if (!gsp_sub(c, c->r[A0], sliding_choke, 0)) return wait_for_mode(c, move);
    }
    if (!in_headhold(c, true)) return wait_for_mode(c, move);
    const bool held = c->r[A0] == P::MODE_HEADHELD;
    if (try_arm && held && load_word(c, P::I_WILL_DIE, A14)) return wait_for_mode(c, move);
    if (move.style != Style::razor && load_word(c, P::IMMOBILIZE_TIME, A14)) return wait_for_mode(c, move);

    if (try_arm) {
        native::hit(arm);
        if (held) {
            if (!call(c, reversal) || !call(c, reversal_message)) return 1;
        } else {
            c->r[A10] = 9;
            if (!create(c, G::MESSAGE_PID, bonus_message)) return 1;
        }
        const auto target = held ? P::WHOHITME : P::WHOIHIT;
        smart_target(c, target);
        c->r[A0] = rd_long(c, c->r[A8] + target);
        set_result_flags(c, c->r[A0]);
        c->r[A14] = 32;
        wr_word(c, c->r[A0] + P::IMMOBILIZE_TIME, 32);
    } else if (move.style != Style::razor && move.style != Style::stop_first) {
        smart_target(c, P::WHOIHIT);
    }
    if (!call_cpp<stop_endless_sound>(c)) return 1;
    if (move.style == Style::stop_first) smart_target(c, P::WHOIHIT);
    c->r[A14] = try_arm ? break_arm : move.animation;
    set_result_flags(c, c->r[A14]);
    wr_long(c, c->r[A8] + P::SPECIAL_MOVE_ADDR, c->r[A14]);
    native::hit(queued);
    if (move.sound1 || move.sound2) {
        if (!play_move_sound(c, move.wrestler_sound, try_arm ? S::GRABHOLD_T1 : move.sound1) ||
            !play_move_sound(c, move.wrestler_sound, try_arm ? S::GRABHOLD_T2 : move.sound2)) return 1;
    }
    return sleep(c, prcslp, 20, move.wakes[try_arm ? arm_recovery : recovery]);
}

int read_input(gsp_t *c, const Combo &move, Wake step)
{
    auto &r = c->r;
    r[A11] = gsp_sub(c, r[A11], 1, 0);
    if (!r[A11]) { native::hit(timeout); return check_mode(c, move); }
    r[A0] = rd_long(c, r[A8] + P::SPECIAL_MOVE_ADDR);
    set_result_flags(c, r[A0]);
    if (r[A0]) { native::hit(busy); return check_mode(c, move); }

    const auto buttons = gsp_sll(c, load_word(c, P::BUT_VAL_DOWN, A0), 4);
    const auto stick = load_word(c, P::STICK_REL_NEW, A1);
    r[A0] = (buttons | stick) & ~(step == button ? move.ignored : 0u);
    c->z = r[A0] == 0;
    if (!r[A0]) { native::hit(waiting); return sleep(c, prcslp, 1, move.wakes[step]); }
    if (gsp_sub(c, r[A0], step == button ? move.button_value : G::J_TOWARD, 0)) {
        native::hit(wrong);
        return check_mode(c, move);
    }
    native::hit(accepted);
    if (step == button) return finish_input(c, move);
    if (step == first_toward) {
        r[A11] = 60;
        set_result_flags(c, r[A11]);
    }
    return sleep(c, prcslp, 1, move.wakes[step + 1]);
}

template<size_t I>
bool bind_combo(const Symbols &s)
{
    auto &move = combos[I];
    const auto entry = s(move.entry_name);
    move.animation = s(move.animation_name);
    for (unsigned k = 0; k < wake_count && move.wake_names[k]; ++k)
        move.wakes[k] = s(move.wake_names[k]);
    if (!s.error.empty()) return false;
    const gsp_native_fn check = [](gsp_t *c) { return check_mode(c, combos[I]); };
    const gsp_native_fn handlers[] = {
        check, [](gsp_t *c) { return read_input(c, combos[I], first_toward); },
        [](gsp_t *c) { return read_input(c, combos[I], second_toward); },
        [](gsp_t *c) { return read_input(c, combos[I], button); }, check, check
    };
    bool ok = gsp_native_register(entry, 1, [](gsp_t *c) { return wait_for_mode(c, combos[I]); }, move.entry_name);
    for (unsigned k = 0; ok && k < wake_count && move.wake_names[k]; ++k)
        ok = gsp_native_register(move.wakes[k], 1, handlers[k], move.entry_name);
    if (!ok) s.error = std::string("cannot register headhold combo ") + move.entry_name;
    return ok;
}

template<size_t... I>
bool bind_combos(const Symbols &s, std::index_sequence<I...>)
{
    return (bind_combo<I>(s) && ...);
}
} // namespace

bool register_hold_combos(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_endless_sound(s);
    bind_process_lists(s);
    bind_life_data(s);
    bind_sound_effects(s);
    prcslp = s("PRCSLP");
    sliding_choke = s("und_sliding_choke_anim");
    break_arm = s("shn_break_arm_anim");
    reversal = s("DO_REVERSAL");
    reversal_message = s("DO_REVERSAL_MESS");
    bonus_message = s("BONUS_MESS");
    return bind_combos(s, std::make_index_sequence<std::size(combos)>{});
}
} // namespace wwf::game
