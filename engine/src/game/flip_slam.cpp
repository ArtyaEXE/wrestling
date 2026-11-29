#include "game/flip_slam.h"
#include "game/announcer_queue.h"
#include "game/headhold_moves.h"
#include "game/move_sequence.h"
#include "game/mproc.h"
#include "game/sound_effects.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
namespace S = eq::sound_h;
struct Flip { MoveSequence sequence; };
Flip move = {{"shn_flipslam", {G::J_UP,G::J_TOWARD,G::B_SPUNCH}, {0,0,G::J_ALL}, 30,
    {"SHAWN::__blk215.lp0.wake","SHAWN::lp?217.wake","SHAWN::lp?219.wake","SHAWN::lp?221.wake","SHAWN::DONE2?226.wake"}}};
uint32_t reversal, message, bonus, animation;
native::Probe getting_up("flip slam: getting up"), blocked("flip slam: locked"), reversed("flip slam: reversal"),
    holding("flip slam: holding"), frozen("flip slam: frozen"), queued("flip slam: queued");

int gate(gsp_t *c, const Flip &m)
{
    c->r[A0] = rd_word(c, c->r[A8] + P::GETUP_TIME);
    set_result_flags(c, c->r[A0]);
    if (c->r[A0]) { native::hit(getting_up); return m.sequence.restart(c); }
    return m.sequence.listen(c);
}
int finish(gsp_t *c, const Flip &m)
{
    auto &r = c->r;
    const auto fighter = r[A8];
    r[A0] = rd_word(c, fighter + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(blocked); return gate(c, m); }
    r[A0] = rd_word(c, fighter + P::PLYRMODE);
    const bool held = !gsp_sub(c, r[A0], P::MODE_HEADHELD, 0);
    if (held || !gsp_sub(c, r[A0], P::MODE_HEADHOLD, 0)) {
        if (held) {
            r[A14] = rd_word(c, fighter + P::I_WILL_DIE);
            set_result_flags(c, r[A14]);
            if (r[A14]) return m.sequence.restart(c);
        }
        r[A14] = rd_word(c, fighter + P::IMMOBILIZE_TIME);
        set_result_flags(c, r[A14]);
        if (r[A14]) { native::hit(frozen); return m.sequence.restart(c); }
        if (held) {
            native::hit(reversed);
            if (!call(c, reversal) || !call(c, message)) return 1;
        } else {
            native::hit(holding);
            r[A10] = 39;
            if (!create(c, G::MESSAGE_PID, bonus)) return 1;
        }
        const auto field = held ? P::WHOHITME : P::WHOIHIT;
        set_hold_target(c, field);
        r[A0] = rd_long(c, fighter + field);
        set_result_flags(c, r[A0]);
        r[A14] = 15;
        wr_word(c, r[A0] + P::IMMOBILIZE_TIME, 15);
        if (!call_cpp<stop_endless_sound>(c)) return 1;
    }
    r[A14] = animation;
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    if (!play_move_sound(c, S::W_SHAWN, S::KICK_T1) || !play_move_sound(c, S::W_SHAWN, S::KICK_T2)) return 1;
    native::hit(queued);
    return m.sequence.recover(c, 20);
}
}
bool register_flip_slam(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_endless_sound(s); bind_process_lists(s); bind_sound_effects(s);
    reversal = s("DO_REVERSAL"); message = s("DO_REVERSAL_MESS");
    bonus = s("BONUS_MESS"); animation = s("shn_flipslam_anim");
    return ThreeEdgeInput<move, gate, finish, false>::bind(s);
}
}
