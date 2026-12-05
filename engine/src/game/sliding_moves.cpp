#include "game/fighter_motion.h"
#include "game/sliding_moves.h"
#include "game/held_controls.h"
#include "game/move_sequence.h"
#include "game/sound_effects.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;
struct Slide {
    MoveSequence sequence;
    bool reject_ground;
    uint32_t wrestler, sound1, sound2, animation;
};
Slide razor = {{"rzr_sliding_rug", {G::J_TOWARD, G::J_TOWARD, G::B_KICK}, {0, 0, G::J_ALL}, 60,
                {"RAZOR::__blk201.lp0.wake", "RAZOR::lp?203.wake", "RAZOR::lp?205.wake", "RAZOR::lp?207.wake", "RAZOR::DONE2?214.wake"}},
               false, S::W_RAZOR, S::GRABHOLD_T1, S::GRABHOLD_T2};
Slide shawn = {{"shn_sliding_kicktoss", {G::J_TOWARD, G::J_TOWARD, G::B_KICK}, {0, 0, G::J_ALL}, 60,
                {"SHAWN::__blk299.lp0.wake", "SHAWN::lp?301.wake", "SHAWN::lp?303.wake", "SHAWN::lp?305.wake", "SHAWN::DONE2?312.wake"}},
               true, S::W_SHAWN, S::KICK_T1, S::KICK_T2};
native::Probe blocked("slide: fighter mode"), locked("slide: uninterruptible"), getting_up("slide: getting up"),
    dead("slide: dead opponent"), down("slide: prone opponent"), ignored("slide: moving away"), queued("slide: queued");
int gate(gsp_t *c, const Slide &move, uint32_t) { return move.sequence.listen(c); }
int finish(gsp_t *c, const Slide &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    for (const auto blocked_mode : {P::MODE_HEADHELD, P::MODE_HEADHOLD, P::MODE_ONGROUND, P::MODE_DEAD}) {
        if (check.equal(mode, blocked_mode)) {
            native::hit(blocked);
            return move.sequence.restart(c);
        }
    }
    if (check.animation_locked(fighter)) { native::hit(locked); return move.sequence.restart(c); }
    if (check.read_word(fighter + P::GETUP_TIME, A0)) { native::hit(getting_up); return move.sequence.restart(c); }

    const auto opponent = opponent_mode(c, fighter);
    check.publish(A0, opponent);
    if (move.reject_ground && check.equal(opponent, P::MODE_ONGROUND)) {
        native::hit(down);
        return gate(c, move, fighter);
    }
    if (check.equal(opponent, P::MODE_DEAD)) { native::hit(dead); return gate(c, move, fighter); }
    const bool ignored_direction = moving_away_from_opponent(c, fighter);
    check.zero_flag(Process(c).base == 0);
    if (ignored_direction) { native::hit(ignored); return gate(c, move, fighter); }
    if (!play_move_sound(c, move.wrestler, move.sound1) || !play_move_sound(c, move.wrestler, move.sound2)) return 1;
    check.publish(A14, move.animation);
    check.flags(move.animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, move.animation);
    native::hit(queued);
    return move.sequence.recover(c, 20);
}
}

bool register_sliding_moves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_input_direction(s);
    bind_process_ptrs(s);
    bind_sound_effects(s);
    razor.animation = s("rzr_sliding_rug_anim");
    shawn.animation = s("shn_sliding_kicktoss_anim");
    return ThreeEdgeInput<razor, gate, finish>::bind(s) && ThreeEdgeInput<shawn, gate, finish>::bind(s);
}
}
