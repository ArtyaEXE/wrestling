#include "game/fighter_motion.h"
#include "game/spirit_moves.h"
#include "game/move_sequence.h"

namespace wwf::game {
namespace {
namespace P = eq::plyr;
namespace G = eq::game;
struct Spirit { MoveSequence sequence; uint32_t animation; };
Spirit push = {{"TAKER::und_spirit_push", {G::J_DOWN, G::J_TOWARD, G::B_KICK}, {0, G::J_UP | G::J_DOWN, G::J_ALL}, 60,
                {"TAKER::__blk279.lp0.wake", "TAKER::lp?281.wake", "TAKER::lp?283.wake", "TAKER::lp?285.wake", "TAKER::done?289.wake"}}};
Spirit pull = {{"TAKER::und_spirit_pull", {G::J_DOWN, G::J_AWAY, G::B_KICK}, {0, G::J_UP | G::J_DOWN, G::J_ALL}, 60,
                {"TAKER::__blk291.lp0.wake", "TAKER::lp?293.wake", "TAKER::lp?295.wake", "TAKER::lp?297.wake", "TAKER::done?301.wake"}}};
native::Probe hold("spirit: headhold"), locked("spirit: uninterruptible"), frozen("spirit: immobilized"),
    blocked("spirit: opponent held"), queued("spirit: queued");

int gate(gsp_t *c, const Spirit &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    if (check.equal(mode, P::MODE_HEADHOLD) || check.equal(mode, P::MODE_HEADHELD)) {
        native::hit(hold);
        return move.sequence.restart(c);
    }
    return move.sequence.listen(c);
}

int finish(gsp_t *c, const Spirit &move, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(locked); return move.sequence.restart(c); }
    if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return move.sequence.restart(c); }
    const auto opponent = opponent_mode(c, fighter);
    check.publish(A0, opponent);
    if (check.equal(opponent, P::MODE_CHOKING) || check.equal(opponent, P::MODE_HEADHELD)) {
        native::hit(blocked);
        return gate(c, move, fighter);
    }
    check.publish(A14, move.animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, move.animation);
    wr_word(c, fighter + P::RUN_TIME, 0);
    const Process task(c);
    if (!check.equal(fighter_word(c, task.base, FighterWord::mode), P::MODE_DEAD))
        set_fighter_word(c, task.base, FighterWord::mode, P::MODE_NORMAL);
    // SLEEP (rather than SLEEPK) loads the duration with MOVI.
    check.flags(180);
    native::hit(queued);
    return move.sequence.recover(c, 180);
}
}
bool register_spirit_moves(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_ptrs(s);
    push.animation = s("und_spirit_push_anim");
    pull.animation = s("und_spirit_pull_anim");
    return ThreeEdgeInput<push, gate, finish>::bind(s) && ThreeEdgeInput<pull, gate, finish>::bind(s);
}
}
