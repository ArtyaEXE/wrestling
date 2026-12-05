// The two headhold combo processes in each wrestler module share one input window per task.
#include "game/fighter_motion.h"
#include "game/hold_combos.h"
#include "game/headhold_moves.h"
#include "game/announcer_queue.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"
#include "xlat/eq.h"

#include <array>
#include "game/native_entries.h"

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

uint32_t prcslp, sliding_choke, break_arm, bonus_message;
native::Probe waiting("hold combo: waiting for input"), timeout("hold combo: deadline expired"),
    busy("hold combo: special already queued"), wrong("hold combo: wrong input"),
    accepted("hold combo: accepted input"), queued("hold combo: queued attack"),
    arm("hold combo: arm break");

enum class HoldRole { none, holder, held };

HoldRole headhold_role(const MoveInputCheck &check, uint32_t fighter, bool either_role)
{
    const auto value = check.read_word(fighter + P::PLYRMODE, A0);
    if (check.equal(value, P::MODE_HEADHOLD)) return HoldRole::holder;
    if (either_role && check.equal(value, P::MODE_HEADHELD)) return HoldRole::held;
    return HoldRole::none;
}

int wait_for_mode(gsp_t *c, const Combo &move)
{
    return sleep(c, prcslp, 1, move.wakes[mode]);
}

int check_mode(gsp_t *c, const Combo &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const bool shawn_arm = move.style == Style::arm_break;
    if (headhold_role(check, fighter, shawn_arm) == HoldRole::none || (!shawn_arm && !combo_available(c, fighter)))
        return wait_for_mode(c, move);
    arm_input_window(c); // First input has the original wrapping countdown.
    return sleep(c, prcslp, 1, move.wakes[first_toward]);
}

int finish_input(gsp_t *c, const Combo &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const bool try_arm = move.style == Style::arm_break && !combo_available(c, fighter);
    if (move.style == Style::taker) {
        const auto animation = fighter_track(c, fighter, FighterTrack::main).read(TrackLong::script);
        check.publish(A0, animation);
        if (check.equal(animation, sliding_choke)) return wait_for_mode(c, move);
    }
    const auto role = headhold_role(check, fighter, true);
    if (role == HoldRole::none) return wait_for_mode(c, move);
    const bool held = role == HoldRole::held;
    if (try_arm && held && check.read_word(fighter + P::I_WILL_DIE, A14)) return wait_for_mode(c, move);
    if (move.style != Style::razor && check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) return wait_for_mode(c, move);

    if (try_arm) {
        native::hit(arm);
        if (held) {
            if (!announce_hold_reversal(c) || !show_move_reversal(c, fighter)) return 1;
        } else if (!create(c, G::MESSAGE_PID, bonus_message, 9)) return 1;
        const auto target = set_hold_target(c, fighter, held ? P::WHOHITME : P::WHOIHIT);
        check.publish(A0, target);
        check.flags(target);
        check.publish(A14, 32);
        wr_word(c, target + P::IMMOBILIZE_TIME, 32);
    } else if (move.style != Style::razor && move.style != Style::stop_first) {
        set_hold_target(c, fighter, P::WHOIHIT);
    }
    if (!stop_move_sound(c)) return 1;
    if (move.style == Style::stop_first) set_hold_target(c, fighter, P::WHOIHIT);
    const auto animation = try_arm ? break_arm : move.animation;
    check.publish(A14, animation);
    check.flags(animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    native::hit(queued);
    if (move.sound1 || move.sound2) {
        if (!play_move_sound(c, move.wrestler_sound, try_arm ? S::GRABHOLD_T1 : move.sound1) ||
            !play_move_sound(c, move.wrestler_sound, try_arm ? S::GRABHOLD_T2 : move.sound2)) return 1;
    }
    return sleep(c, prcslp, 20, move.wakes[try_arm ? arm_recovery : recovery]);
}

int read_input(gsp_t *c, const Combo &move, Wake step)
{
    const auto window = resume_input_window(c);
    const auto result = read_switch_edge(c, window, step == button ? move.button_value : G::J_TOWARD,
                                         step == button ? move.ignored : 0u);
    if (result == SwitchEdge::expired) { native::hit(timeout); return check_mode(c, move, window.fighter); }
    if (result == SwitchEdge::pending) { native::hit(busy); return check_mode(c, move, window.fighter); }
    if (result == SwitchEdge::waiting) { native::hit(waiting); return sleep(c, prcslp, 1, move.wakes[step]); }
    if (result == SwitchEdge::wrong) { native::hit(wrong); return check_mode(c, move, window.fighter); }
    native::hit(accepted);
    if (step == button) return finish_input(c, move, window.fighter);
    if (step == first_toward) {
        publish_input_window(c, 60);
        MoveInputCheck(c).flags(60);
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
    const gsp_native_fn check = [](gsp_t *c) { return check_mode(c, combos[I], resume_input_window(c).fighter); };
    const gsp_native_fn handlers[] = {
        check, [](gsp_t *c) { return read_input(c, combos[I], first_toward); },
        [](gsp_t *c) { return read_input(c, combos[I], second_toward); },
        [](gsp_t *c) { return read_input(c, combos[I], button); }, check, check
    };
    bool ok = register_native_entry(entry, [](gsp_t *c) { return wait_for_mode(c, combos[I]); }, move.entry_name);
    for (unsigned k = 0; ok && k < wake_count && move.wake_names[k]; ++k)
        ok = register_native_entry(move.wakes[k], handlers[k], move.entry_name);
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
    bind_reversal_voice(s);
    bind_reversal_message(s);
    bonus_message = s("BONUS_MESS");
    return bind_combos(s, std::make_index_sequence<std::size(combos)>{});
}
} // namespace wwf::game
