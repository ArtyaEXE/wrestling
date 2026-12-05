#include "game/fighter_motion.h"
#include "game/headhold_moves.h"
#include "game/announcer_queue.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;

enum Wake { gate, first, second, button, recovery, wake_count };
enum class Style { standard, sound_first, role_animation };
struct Hold {
    const char *entry;
    unsigned first_edge, second_edge, button_edge, second_ignored;
    bool check_getup;
    int bonus;
    unsigned message_pid, freeze;
    Style style;
    const char *anim, *reversal_anim;
    Reg animation_register;
    unsigned wrestler, sound1, sound2;
    const char *names[wake_count];
    uint32_t animation, reversed, wakes[wake_count];
};
Hold moves[] = {
    {"bam_hdhold_pogo", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     31, G::MESSAGE_PID, 15, Style::standard, "bam_pogo_anim", nullptr, A14,
     S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"BAM::__blk197.lp0.wake", "BAM::lp?199.wake", "BAM::lp?201.wake", "BAM::lp?203.wake", "BAM::DONE2?208.wake"}},
    {"bam_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     7, G::MESSAGE_PID, 15, Style::standard, "bam_3_pile_driver_anim", nullptr, A14,
     S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"BAM::__blk214.lp0.wake", "BAM::lp?216.wake", "BAM::lp?218.wake", "BAM::lp?220.wake", "BAM::DONE2?225.wake"}},
    {"hrt_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     35, G::MESSAGE_PID, 15, Style::sound_first, "hrt_3_pile_driver_anim", nullptr, A0,
     S::W_BRET, S::GRABFLING_T1, S::GRABFLING_T2,
     {"BRET::__blk236.lp0.wake", "BRET::lp?238.wake", "BRET::lp?240.wake", "BRET::lp?242.wake", "BRET::DONE2?247.wake"}},
    {"hrt_hdhold_ddt", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     16, G::MESSAGE_PID, 15, Style::standard, "hrt_hh_2_ddt_anim", nullptr, A0,
     0, 0, 0,
     {"BRET::__blk249.lp0.wake", "BRET::lp?252.wake", "BRET::lp?254.wake", "BRET::lp?256.wake", "BRET::__blk249.is_reversal.wake"}},
    {"hrt_hdhold_faceslam", G::J_DOWN, G::J_TOWARD, G::B_PUNCH, G::J_UP | G::J_DOWN, false,
     20, G::MESSAGE_PID, 15, Style::standard, "hrt_3_face_driver2_anim", nullptr, A0,
     0, 0, 0,
     {"BRET::__blk262.lp0.wake", "BRET::lp?265.wake", "BRET::lp?267.wake", "BRET::lp?269.wake", "BRET::__blk262.is_reversal.wake"}},
    {"dnk_hdhold_slam", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     1, G::MESSAGE_PID, 15, Style::sound_first, "dnk_3_head_slam_anim", nullptr, A14,
     S::W_DOINK, S::FLYKICK_T1, S::FLYKICK_T2,
     {"DOINK::__blk204.lp0.wake", "DOINK::lp?206.wake", "DOINK::lp?208.wake", "DOINK::lp?210.wake", "DOINK::DONE2?215.wake"}},
    {"dnk_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     7, G::MESSAGE_PID, 15, Style::sound_first, "dnk_3_pile_driver_anim", nullptr, A14,
     S::W_DOINK, S::FLYKICK_T1, S::FLYKICK_T2,
     {"DOINK::__blk217.lp0.wake", "DOINK::lp?219.wake", "DOINK::lp?221.wake", "DOINK::lp?223.wake", "DOINK::DONE2?228.wake"}},
    {"lex_hdhold_pile", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     42, G::MESSAGE_PID, 15, Style::standard, "lex_vsuplex_anim", nullptr, A0,
     S::W_LUGER, S::FLYKICK_T1, S::FLYKICK_T2,
     {"LEX::__blk199.lp0.wake", "LEX::lp?202.wake", "LEX::lp?204.wake", "LEX::lp?206.wake", "LEX::DONE2?211.wake"}},
    {"lex_hdhold_elbow_face", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     6, G::MESSAGE_PID, 15, Style::role_animation, "lex_grab2elbow_anim", "lex_grab2elbow_rev_anim", A1,
     S::W_LUGER, S::FLYKICK_T1, S::FLYKICK_T2,
     {"LEX::__blk213.lp0.wake", "LEX::lp?216.wake", "LEX::lp?218.wake", "LEX::lp?220.wake", "LEX::DONE2?225.wake"}},
    {"lex_hdhold_graboh", G::J_DOWN, G::J_TOWARD, G::B_KICK, G::J_UP | G::J_DOWN, false,
     -1, G::MESSAGE_PID, 15, Style::standard, "lex_4_graboh_anim", nullptr, A14,
     S::W_LUGER, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"LEX::__blk242.lp0.wake", "LEX::lp?244.wake", "LEX::lp?246.wake", "LEX::lp?248.wake", "LEX::DONE2?252.wake"}},
    {"rzr_hdhold_edge", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     33, G::MESSAGE_PID, 15, Style::standard, "rzr_razors_edge_anim", nullptr, A14,
     S::W_RAZOR, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"RAZOR::__blk216.lp0.wake", "RAZOR::lp?218.wake", "RAZOR::lp?220.wake", "RAZOR::lp?222.wake", "RAZOR::DONE2?227.wake"}},
    {"rzr_hdhold_pile", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     7, G::MESSAGE_PID, 15, Style::standard, "rzr_3_pile_driver_anim", nullptr, A14,
     S::W_RAZOR, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"RAZOR::__blk229.lp0.wake", "RAZOR::lp?231.wake", "RAZOR::lp?233.wake", "RAZOR::lp?235.wake", "RAZOR::DONE2?240.wake"}},
    {"rzr_hdhold_rug", G::J_DOWN, G::J_DOWN, G::B_KICK, 0, false,
     6, G::MESSAGE_PID, 15, Style::standard, "rzr_rugshake2_anim", nullptr, A14,
     0, 0, 0,
     {"RAZOR::__blk242.lp0.wake", "RAZOR::lp?244.wake", "RAZOR::lp?246.wake", "RAZOR::lp?248.wake", "RAZOR::__blk242.is_reversal.wake"}},
    {"shn_hdhold_suplex", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, true,
     1, G::MESSAGE_PID, 15, Style::standard, "shn_gsuplex_anim", nullptr, A14,
     S::W_SHAWN, S::KICK_T1, S::KICK_T2,
     {"SHAWN::__blk245.lp0.wake", "SHAWN::lp?247.wake", "SHAWN::lp?249.wake", "SHAWN::lp?251.wake", "SHAWN::DONE2?256.wake"}},
    {"shn_hdhold_kicktoss", G::J_TOWARD, G::J_TOWARD, G::B_KICK, 0, true,
     36, G::MESSAGE_PID, 25, Style::sound_first, "shn_sliding_kicktoss_anim", nullptr, A14,
     S::W_SHAWN, S::KICK_T1, S::KICK_T2,
     {"SHAWN::__blk258.lp0.wake", "SHAWN::lp?260.wake", "SHAWN::lp?262.wake", "SHAWN::lp?264.wake", "SHAWN::DONE2?269.wake"}},
    {"shn_hdhold_frank", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, true,
     3, G::MESSAGE_PID, 32, Style::standard, "shn_fstein_anim", nullptr, A14,
     S::W_SHAWN, S::KICK_T1, S::KICK_T2,
     {"SHAWN::__blk271.lp0.wake", "SHAWN::lp?273.wake", "SHAWN::lp?275.wake", "SHAWN::lp?277.wake", "SHAWN::DONE2?282.wake"}},
    {"shn_hdhold_butts", G::J_TOWARD, G::J_TOWARD, G::B_SKICK, 0, true,
     3, G::MESSAGE_PID, 32, Style::standard, "shn_rpt_hdbutts_anim", nullptr, A14,
     0, 0, 0,
     {"SHAWN::__blk284.lp0.wake", "SHAWN::lp?286.wake", "SHAWN::lp?288.wake", "SHAWN::lp?290.wake", "SHAWN::__blk284.is_reversal.wake"}},
    {"und_hdhold_neckbrk", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     1, G::MESSAGE_PID, 15, Style::standard, "und_neckbreaker_anim", nullptr, A14,
     S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"TAKER::__blk229.lp0.wake", "TAKER::lp?231.wake", "TAKER::lp?233.wake", "TAKER::lp?235.wake", "TAKER::DONE2?240.wake"}},
    {"und_hdhold_faceslam", G::J_DOWN, G::J_DOWN, G::B_KICK, 0, false,
     1, G::MESSAGE_PID, 15, Style::standard, "und_choke_face_slam_anim", nullptr, A14,
     S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"TAKER::__blk242.lp0.wake", "TAKER::lp?244.wake", "TAKER::lp?246.wake", "TAKER::lp?248.wake", "TAKER::DONE2?253.wake"}},
    {"und_hdhold_pile", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     29, G::MESSAGE_PID, 15, Style::standard, "und_pile_anim", nullptr, A14,
     S::W_BAMBAM, S::GRABHOLD_T1, S::GRABHOLD_T2,
     {"TAKER::__blk255.lp0.wake", "TAKER::lp?257.wake", "TAKER::lp?259.wake", "TAKER::lp?261.wake", "TAKER::DONE2?266.wake"}},
    {"yok_hdhold_suplex", G::J_DOWN, G::J_DOWN, G::B_SKICK, 0, false,
     42, G::MESSAGE_PID, 30, Style::standard, "yok_vsuplex_anim", nullptr, A14,
     S::W_YOKO, S::GRABFLING_T1, S::GRABFLING_T2,
     {"YOKO::__blk220.lp0.wake", "YOKO::lp?222.wake", "YOKO::lp?224.wake", "YOKO::lp?226.wake", "YOKO::DONE2?231.wake"}},
    {"yok_hdhold_scissor", G::J_TOWARD, G::J_TOWARD, G::B_SPUNCH, 0, false,
     34, 0, 32, Style::standard, "yok_scissor_anim", nullptr, A14,
     S::W_YOKO, S::GRABFLING_T1, S::GRABFLING_T2,
     {"YOKO::__blk233.lp0.wake", "YOKO::lp?235.wake", "YOKO::lp?237.wake", "YOKO::lp?239.wake", "YOKO::DONE2?244.wake"}},
};
uint32_t prcslp, bonus_message;
native::Probe getup("headhold: getting up"), no_hold("headhold: outside hold"), dead("headhold: dying"),
    frozen("headhold: immobilized"), counter("headhold: reversal"), attack("headhold: attacking"),
    ready("headhold: accepted edge"), late("headhold: timeout"), busy("headhold: pending"),
    idle("headhold: waiting"), wrong("headhold: wrong edge"), queued("headhold: queued");

int await_mode(gsp_t *c, const Hold &move) { return sleep(c, prcslp, 1, move.wakes[gate]); }

int arm(gsp_t *c, const Hold &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (move.check_getup && check.read_word(fighter + P::GETUP_TIME, A0)) {
        native::hit(getup);
        return await_mode(c, move);
    }
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (!check.equal(mode, P::MODE_HEADHOLD) && !check.equal(mode, P::MODE_HEADHELD)) {
        native::hit(no_hold);
        return await_mode(c, move);
    }
    arm_input_window(c);
    return sleep(c, prcslp, 1, move.wakes[first]);
}

bool sound(gsp_t *c, const Hold &move)
{
    return !move.sound1 || (play_move_sound(c, move.wrestler, move.sound1) &&
                            play_move_sound(c, move.wrestler, move.sound2));
}

int finish(gsp_t *c, const Hold &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    check.publish(A0, mode);
    const bool held = !check.equal(mode, P::MODE_HEADHOLD);
    if (held) {
        if (!check.equal(mode, P::MODE_HEADHELD)) { native::hit(no_hold); return await_mode(c, move); }
        if (check.read_word(fighter + P::I_WILL_DIE, A14)) { native::hit(dead); return await_mode(c, move); }
    }
    if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return await_mode(c, move); }
    if (held) {
        native::hit(counter);
        if (!announce_hold_reversal(c) || !show_move_reversal(c, fighter)) return 1;
    } else {
        native::hit(attack);
        if (move.bonus >= 0 && !create(c, move.message_pid, bonus_message, move.bonus)) return 1;
    }
    const auto source = held ? P::WHOHITME : P::WHOIHIT;
    const auto target = set_hold_target(c, fighter, source);
    check.publish(A0, target);
    check.flags(target);
    const auto animation = held && move.reversed ? move.reversed : move.animation;
    if (move.style == Style::role_animation) {
        check.publish(A1, animation);
        check.flags(animation);
    }
    check.publish(A14, move.freeze);
    wr_word(c, target + P::IMMOBILIZE_TIME, move.freeze);
    if (move.style == Style::role_animation) wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    if (!stop_move_sound(c)) return 1;
    if (move.style == Style::sound_first && !sound(c, move)) return 1;
    if (move.style != Style::role_animation) {
        check.publish(move.animation_register, animation);
        check.flags(animation);
        wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    }
    if (move.style != Style::sound_first && !sound(c, move)) return 1;
    native::hit(queued);
    return sleep(c, prcslp, 20, move.wakes[recovery]);
}

int input(gsp_t *c, const Hold &move, Wake step)
{
    const auto expected = step == first ? move.first_edge : step == second ? move.second_edge : move.button_edge;
    const auto ignored = step == button ? G::J_ALL : step == second ? move.second_ignored : 0u;
    const auto window = resume_input_window(c);
    switch (read_switch_edge(c, window, expected, ignored)) {
    case SwitchEdge::expired: native::hit(late); return arm(c, move, window.fighter);
    case SwitchEdge::pending: native::hit(busy); return arm(c, move, window.fighter);
    case SwitchEdge::wrong: native::hit(wrong); return arm(c, move, window.fighter);
    case SwitchEdge::waiting: native::hit(idle); return sleep(c, prcslp, 1, move.wakes[step]);
    case SwitchEdge::matched: break;
    }
    native::hit(ready);
    if (step == button) return finish(c, move, window.fighter);
    if (step == first) {
        publish_input_window(c, 60);
        MoveInputCheck(c).flags(60);
    }
    return sleep(c, prcslp, 1, move.wakes[step + 1]);
}

template<size_t I>
bool bind(const Symbols &s)
{
    auto &move = moves[I];
    move.animation = s(move.anim);
    if (move.reversal_anim) move.reversed = s(move.reversal_anim);
    const auto entry = s(move.entry);
    const gsp_native_fn handlers[] = {
        [](gsp_t *c){ return arm(c, moves[I], resume_input_window(c).fighter); }, [](gsp_t *c){ return input(c, moves[I], first); },
        [](gsp_t *c){ return input(c, moves[I], second); }, [](gsp_t *c){ return input(c, moves[I], button); },
        [](gsp_t *c){ return arm(c, moves[I], resume_input_window(c).fighter); }
    };
    bool ok = entry && register_native_entry(entry, [](gsp_t *c){ return await_mode(c, moves[I]); }, move.entry);
    for (unsigned k = 0; ok && k < wake_count; ++k) {
        move.wakes[k] = s(move.names[k]);
        ok = move.wakes[k] && register_native_entry(move.wakes[k], handlers[k], move.entry);
    }
    if (!ok && s.error.empty()) s.error = std::string("cannot register ") + move.entry;
    return ok && s.error.empty();
}
template<size_t... I>
bool bind_moves(const Symbols &s, std::index_sequence<I...>) { return (bind<I>(s) && ...); }
}

uint32_t set_hold_target(gsp_t *c, uint32_t fighter, uint32_t source)
{
    const MoveInputCheck check(c);
    const auto previous = rd_word(c, fighter + P::STATUS_FLAGS);
    const auto flags = previous | P::M_SMART_ATTACK;
    check.flags(previous);
    check.zero_flag(false);
    check.publish(A14, flags);
    wr_word(c, fighter + P::STATUS_FLAGS, flags);
    const auto target = rd_long(c, fighter + source);
    wr_long(c, fighter + P::SMART_TARGET, target);
    return target;
}

bool register_headhold_moves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_endless_sound(s);
    bind_process_lists(s);
    bind_sound_effects(s);
    prcslp = s("PRCSLP");
    bind_reversal_voice(s);
    bind_reversal_message(s);
    bonus_message = s("BONUS_MESS");
    return bind_moves(s, std::make_index_sequence<std::size(moves)>{});
}
}
