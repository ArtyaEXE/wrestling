// All eight *_grab_toss_air processes use the same three input edges.
#include "game/fighter_motion.h"
#include "game/grab_toss.h"
#include "game/announcer_queue.h"
#include "game/sound_effects.h"
#include "game/switch_input.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
namespace S = eq::sound_h;

enum Wake { arm, first_away, second_away, punch, ground_recovery, air_recovery, wake_count };
enum class Style { standard, bam, razor, taker };
struct Toss {
    const char *entry;
    unsigned distance;
    Style style;
    unsigned wrestler, sound1, sound2;
    const char *animation_names[2][2]; // Ground/air, facing up/down. A single animation is facing-independent.
    const char *wake_names[wake_count];
    uint32_t animations[2][2], wakes[wake_count];
};

Toss moves[] = {
    {"bam_grab_toss_air", 104, Style::bam, S::W_BAMBAM, S::HIPTOSS_T1, S::PUNCH_T2,
     {{"bam_3_hiptoss_anim"}, {"bam_3_hiptoss2_anim"}},
     {"BAM::__blk249.lp0.wake", "BAM::lp?251.wake", "BAM::lp?253.wake", "BAM::lp?255.wake", "BAM::DONE2?260.wake", "BAM::DONE2?262.wake"}},
    {"hrt_grab_toss_air", 112, Style::standard, S::W_BRET, S::HIPTOSS_T1, S::PUNCH_T2,
     {{"hrt_hiptoss_anim"}, {"hrt_hiptoss2_anim"}},
     {"BRET::__blk275.lp0.wake", "BRET::lp?278.wake", "BRET::lp?280.wake", "BRET::lp?282.wake", "BRET::DONE2?287.wake", "BRET::DONE2?289.wake"}},
    {"dnk_grab_toss_air", 108, Style::standard, S::W_DOINK, S::GRABFLING_T1, S::PUNCH_T2,
     {{"dnk_2_hiptoss_anim", "dnk_4_hiptoss_anim"}, {"dnk_2_hiptoss2_anim", "dnk_4_hiptoss2_anim"}},
     {"DOINK::__blk250.lp0.wake", "DOINK::lp?252.wake", "DOINK::lp?254.wake", "DOINK::lp?256.wake", "DOINK::DONE2?262.wake", "DOINK::DONE2?265.wake"}},
    {"lex_grab_toss_air", 108, Style::standard, S::W_LUGER, S::GRABFLING_T1, S::PUNCH_T2,
     {{"lex_hiptoss_anim"}, {"lex_hiptoss2_anim"}},
     {"LEX::__blk227.lp0.wake", "LEX::lp?229.wake", "LEX::lp?231.wake", "LEX::lp?233.wake", "LEX::DONE2?238.wake", "LEX::DONE2?240.wake"}},
    {"rzr_grab_toss_air", 104, Style::razor, S::W_RAZOR, S::GRABFLING_T1, S::PUNCH_T2,
     {{"rzr_2_hiptoss_anim", "rzr_4_hiptoss_anim"}, {"rzr_2_hiptoss2_anim", "rzr_4_hiptoss2_anim"}},
     {"RAZOR::__blk272.lp0.wake", "RAZOR::lp?274.wake", "RAZOR::lp?276.wake", "RAZOR::lp?278.wake", "RAZOR::DONE2?284.wake", "RAZOR::DONE2?287.wake"}},
    {"shn_grab_toss_air", 108, Style::standard, S::W_SHAWN, S::HIPTOSS_T1, S::PUNCH_T2,
     {{"shn_2_hiptoss_anim", "shn_4_hiptoss_anim"}, {"shn_2_hiptoss2_anim", "shn_4_hiptoss2_anim"}},
     {"SHAWN::__blk228.lp0.wake", "SHAWN::lp?230.wake", "SHAWN::lp?232.wake", "SHAWN::lp?234.wake", "SHAWN::DONE2?240.wake", "SHAWN::DONE2?243.wake"}},
    {"und_grab_toss_air", 104, Style::taker, S::W_TAKER, S::HIPTOSS_T1, S::HIPTOSS_T2,
     {{"und_2_snapmirror_anim", "und_4_snapmirror_anim"}, {"und_2_snapmirror2_anim", "und_4_snapmirror2_anim"}},
     {"TAKER::__blk303.lp0.wake", "TAKER::lp?305.wake", "TAKER::lp?307.wake", "TAKER::lp?309.wake", "TAKER::done?317.wake"}},
    {"yok_grab_toss_air", 108, Style::standard, S::W_YOKO, S::GRABFLING_T1, S::PUNCH_T2,
     {{"yok_2_hiptoss_anim", "yok_4_hiptoss_anim"}, {"yok_2_hiptoss2_anim", "yok_4_hiptoss2_anim"}},
     {"YOKO::__blk203.lp0.wake", "YOKO::lp?205.wake", "YOKO::lp?207.wake", "YOKO::lp?209.wake", "YOKO::DONE2?215.wake", "YOKO::DONE2?218.wake"}},
};

uint32_t prcslp;
native::Probe deadline("grab toss: deadline"), pending("grab toss: pending"), wrong("grab toss: wrong edge"),
    idle("grab toss: waiting"), accepted("grab toss: accepted edge"), locked("grab toss: uninterruptible"),
    holding("grab toss: holding"), blocked("grab toss: opponent down"), air("grab toss: airborne opponent"),
    leaping("grab toss: leaping opponent"), too_far("grab toss: beyond reach"), ground("grab toss: in reach"),
    detach("grab toss: detach"), stop_loop("grab toss: stop endless sound");

int start(gsp_t *c, const Toss &move) { return sleep(c, prcslp, 1, move.wakes[arm]); }
int listen(gsp_t *c, const Toss &move)
{
    arm_input_window(c); // Both following edges share the 40-tick budget.
    return sleep(c, prcslp, 1, move.wakes[first_away]);
}

int finish(gsp_t *c, const Toss &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(locked); return listen(c, move); }
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (check.equal(mode, P::MODE_HEADHOLD)) { native::hit(holding); return start(c, move); }

    const auto process = Process(c).base;
    const auto mode_of_opponent = opponent_mode(c, fighter);
    check.publish(A0, mode_of_opponent);
    if (check.equal(mode_of_opponent, P::MODE_ONGROUND) || check.equal(mode_of_opponent, P::MODE_DEAD)) {
        native::hit(blocked);
        return listen(c, move);
    }
    bool airborne = check.equal(mode_of_opponent, P::MODE_INAIR) || check.equal(mode_of_opponent, P::MODE_INAIR2);
    if (airborne) {
        native::hit(air);
    } else {
        if (move.style == Style::razor) {
            native::hit(stop_loop);
            if (!stop_move_sound(c)) return 1;
        }
        const auto opponent = opponent_process(c, fighter);
        check.publish(A0, opponent);
        const auto attack = fighter_word(c, opponent, FighterWord::attack_type);
        airborne = check.equal(attack, eq::damage::AT_LEAPING);
        if (airborne) native::hit(leaping);
        else {
            const auto distance = static_cast<int32_t>(fighter_target(c, fighter, TargetField::distance));
            if (check.beyond(distance, move.distance)) { native::hit(too_far); return listen(c, move); }
            native::hit(ground);
        }
    }
    const auto &animations = move.animations[airborne];
    auto animation = animations[0];
    if (animations[1]) {
        const auto facing = fighter_word(c, process, FighterWord::facing);
        check.publish(A14, facing);
        if (!(facing & (1u << G::MOVE_UP_BIT))) animation = animations[1];
    }
    if (move.style == Style::bam) check.publish(A14, animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    if (!play_move_sound(c, move.wrestler, move.sound1) || !play_move_sound(c, move.wrestler, move.sound2)) return 1;
    if (move.style == Style::taker) {
        native::hit(detach);
        set_grapple_partner(c, fighter, 0);
        if (!check.equal(fighter_word(c, process, FighterWord::mode), P::MODE_DEAD))
            set_fighter_word(c, process, FighterWord::mode, P::MODE_NORMAL);
        check.flags(0);
    }
    return sleep(c, prcslp, 20, move.wakes[airborne && move.style != Style::taker ? air_recovery : ground_recovery]);
}

int input(gsp_t *c, const Toss &move, Wake step)
{
    const auto window = resume_input_window(c);
    switch (read_switch_edge(c, window, step == punch ? G::B_PUNCH : G::J_AWAY, step == punch ? G::J_ALL : 0u)) {
    case SwitchEdge::expired: native::hit(deadline); return listen(c, move);
    case SwitchEdge::pending: native::hit(pending); return listen(c, move);
    case SwitchEdge::waiting: native::hit(idle); return sleep(c, prcslp, 1, move.wakes[step]);
    case SwitchEdge::wrong: native::hit(wrong); return listen(c, move);
    case SwitchEdge::matched: break;
    }
    native::hit(accepted);
    if (step == punch) return finish(c, move, window.fighter);
    if (step == first_away) {
        publish_input_window(c, 40);
        MoveInputCheck(c).flags(40);
    }
    return sleep(c, prcslp, 1, move.wakes[step + 1]);
}

template<size_t I>
bool bind(const Symbols &s)
{
    auto &move = moves[I];
    for (unsigned a = 0; a < 2; ++a)
        for (unsigned f = 0; f < 2 && move.animation_names[a][f]; ++f)
            move.animations[a][f] = s(move.animation_names[a][f]);
    const gsp_native_fn handlers[] = {
        [](gsp_t *c) { return listen(c, moves[I]); },
        [](gsp_t *c) { return input(c, moves[I], first_away); },
        [](gsp_t *c) { return input(c, moves[I], second_away); },
        [](gsp_t *c) { return input(c, moves[I], punch); },
        [](gsp_t *c) { return listen(c, moves[I]); },
        [](gsp_t *c) { return listen(c, moves[I]); }
    };
    const auto entry = s(move.entry);
    bool ok = entry && register_native_entry(entry, [](gsp_t *c){ return start(c, moves[I]); }, move.entry);
    for (unsigned k = 0; ok && k < wake_count && move.wake_names[k]; ++k) {
        move.wakes[k] = s(move.wake_names[k]);
        ok = move.wakes[k] && register_native_entry(move.wakes[k], handlers[k], move.entry);
    }
    if (!ok && s.error.empty()) s.error = std::string("cannot register ") + move.entry;
    return ok && s.error.empty();
}
template<size_t... I>
bool bind_moves(const Symbols &s, std::index_sequence<I...>) { return (bind<I>(s) && ...); }
}

bool register_grab_toss(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_sound_effects(s);
    bind_endless_sound(s);
    bind_process_ptrs(s);
    prcslp = s("PRCSLP");
    return bind_moves(s, std::make_index_sequence<std::size(moves)>{});
}
}
