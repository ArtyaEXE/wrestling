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
int gate(gsp_t *c, const Slide &move) { return move.sequence.listen(c); }
int finish(gsp_t *c, const Slide &move)
{
    auto &r = c->r;
    const auto fighter = r[A8];
    const auto mode = rd_word(c, fighter + P::PLYRMODE);
    for (const auto blocked_mode : {P::MODE_HEADHELD, P::MODE_HEADHOLD, P::MODE_ONGROUND, P::MODE_DEAD}) {
        if (!gsp_sub(c, mode, blocked_mode, 0)) {
            native::hit(blocked);
            return move.sequence.restart(c);
        }
    }
    r[A0] = rd_word(c, fighter + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(locked); return move.sequence.restart(c); }
    r[A0] = rd_word(c, fighter + P::GETUP_TIME);
    set_result_flags(c, r[A0]);
    if (r[A0]) { native::hit(getting_up); return move.sequence.restart(c); }

    std::swap(r[A8], r[A13]);
    { const Frame frame(c); get_opp_plyrmode(c); }
    std::swap(r[A8], r[A13]);
    if (move.reject_ground && !gsp_sub(c, r[A0], P::MODE_ONGROUND, 0)) {
        native::hit(down);
        return gate(c, move);
    }
    if (!gsp_sub(c, r[A0], P::MODE_DEAD, 0)) { native::hit(dead); return gate(c, move); }
    std::swap(r[A8], r[A13]);
    { const Frame frame(c); ck_ignore(c); }
    std::swap(r[A8], r[A13]);
    c->z = r[A13] == 0;
    if (c->c) { native::hit(ignored); return gate(c, move); }
    if (!play_move_sound(c, move.wrestler, move.sound1) || !play_move_sound(c, move.wrestler, move.sound2)) return 1;
    r[A14] = move.animation;
    set_result_flags(c, r[A14]);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, r[A14]);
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
