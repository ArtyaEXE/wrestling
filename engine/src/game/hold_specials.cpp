#include "game/fighter_motion.h"
#include "game/hold_specials.h"
#include "game/announcer_queue.h"
#include "game/move_sequence.h"
#include "game/sound_effects.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;
struct Special {
    MoveSequence sequence;
    bool must_still_hold;
    unsigned wrestler, first_sound, second_sound;
    uint32_t animation;
};
Special buzz = {{"dnk_hdhold_buzz", {G::J_DOWN, G::J_TOWARD, G::B_PUNCH}, {0, G::J_DOWN | G::J_UP, G::J_ALL}, 60,
                 {"DOINK::__blk335.lp0.wake", "DOINK::lp?337.wake", "DOINK::lp?339.wake", "DOINK::lp?341.wake", "DOINK::DONE1?343.wake"}},
                true, S::W_DOINK, S::HDBUTT_T1, 0};
Special salt = {{"yok_salt_throw", {G::J_DOWN, G::J_TOWARD, G::B_PUNCH}, {0, G::J_DOWN | G::J_UP, G::J_ALL}, 60,
                 {"YOKO::__blk268.lp0.wake", "YOKO::lp?270.wake", "YOKO::lp?272.wake", "YOKO::lp?274.wake", "YOKO::DONE2?276.wake"}},
                false, S::W_YOKO, S::LBOWDROP_T1, S::LBOWDROP_T2};
native::Probe waiting("hold special: waiting for hold"), lost("hold special: lost grip"), queued("hold special: queued");

int gate(gsp_t *c, const Special &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (!check.equal(mode, P::MODE_HEADHOLD) && !check.equal(mode, P::MODE_HEADHELD)) {
        native::hit(waiting);
        return move.sequence.restart(c);
    }
    return move.sequence.listen(c);
}
int finish(gsp_t *c, const Special &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (move.must_still_hold && !check.equal(fighter_word(c, fighter, FighterWord::mode), P::MODE_HEADHOLD)) {
        native::hit(lost);
        return move.sequence.restart(c);
    }
    if (!stop_move_sound(c)) return 1;
    check.publish(move.must_still_hold ? A14 : A0, move.animation);
    check.flags(move.animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, move.animation);
    if (!play_move_sound(c, move.wrestler, move.first_sound)) return 1;
    if (move.second_sound && !play_move_sound(c, move.wrestler, move.second_sound)) return 1;
    native::hit(queued);
    check.flags(120);
    return move.sequence.recover(c, 120);
}
}
bool register_hold_specials(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_endless_sound(s);
    bind_sound_effects(s);
    buzz.animation = s("dnk_4_buzz_anim");
    salt.animation = s("yok_4_salt_anim");
    return ThreeEdgeInput<buzz, gate, finish>::bind(s) && ThreeEdgeInput<salt, gate, finish>::bind(s);
}
}
