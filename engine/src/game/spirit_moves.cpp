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

int gate(gsp_t *c, const Spirit &move)
{
    const auto mode = rd_word(c, c->r[A8] + P::PLYRMODE);
    if (!gsp_sub(c, mode, P::MODE_HEADHOLD, 0) || !gsp_sub(c, mode, P::MODE_HEADHELD, 0)) {
        native::hit(hold);
        return move.sequence.restart(c);
    }
    return move.sequence.listen(c);
}

int finish(gsp_t *c, const Spirit &move)
{
    auto &r = c->r;
    const auto fighter = r[A8];
    r[A0] = rd_word(c, fighter + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(locked); return move.sequence.restart(c); }
    r[A14] = rd_word(c, fighter + P::IMMOBILIZE_TIME);
    set_result_flags(c, r[A14]);
    if (r[A14]) { native::hit(frozen); return move.sequence.restart(c); }
    std::swap(r[A13], r[A8]);
    { const Frame frame(c); get_opp_plyrmode(c); }
    std::swap(r[A13], r[A8]);
    if (!gsp_sub(c, r[A0], P::MODE_CHOKING, 0) || !gsp_sub(c, r[A0], P::MODE_HEADHELD, 0)) {
        native::hit(blocked);
        return gate(c, move);
    }
    r[A14] = move.animation;
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, r[A14]);
    wr_word(c, fighter + P::RUN_TIME, 0);
    if (gsp_sub(c, rd_word(c, r[A13] + P::PLYRMODE), P::MODE_DEAD, 0))
        wr_word(c, r[A13] + P::PLYRMODE, P::MODE_NORMAL);
    // SLEEP (rather than SLEEPK) loads the duration with MOVI.
    set_result_flags(c, 180);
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
