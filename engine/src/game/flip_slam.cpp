#include "game/fighter_motion.h"
#include "game/flip_slam.h"
#include "game/announcer_queue.h"
#include "game/headhold_moves.h"
#include "game/lifebar.h"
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
uint32_t bonus, animation;
native::Probe getting_up("flip slam: getting up"), blocked("flip slam: locked"), reversed("flip slam: reversal"),
    holding("flip slam: holding"), frozen("flip slam: frozen"), queued("flip slam: queued");

int gate(gsp_t *c, const Flip &m, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.read_word(fighter + P::GETUP_TIME, A0)) { native::hit(getting_up); return m.sequence.restart(c); }
    return m.sequence.listen(c);
}
int finish(gsp_t *c, const Flip &m, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(blocked); return gate(c, m, fighter); }
    const auto mode = fighter_word(c, fighter, FighterWord::mode);
    check.publish(A0, mode);
    const bool held = check.equal(mode, P::MODE_HEADHELD);
    if (held || check.equal(mode, P::MODE_HEADHOLD)) {
        if (held && check.read_word(fighter + P::I_WILL_DIE, A14)) return m.sequence.restart(c);
        if (check.read_word(fighter + P::IMMOBILIZE_TIME, A14)) { native::hit(frozen); return m.sequence.restart(c); }
        if (held) {
            native::hit(reversed);
            if (!announce_hold_reversal(c) || !show_move_reversal(c, fighter)) return 1;
        } else {
            native::hit(holding);
            if (!create(c, G::MESSAGE_PID, bonus, 39)) return 1;
        }
        const auto target = set_hold_target(c, fighter, held ? P::WHOHITME : P::WHOIHIT);
        check.publish(A0, target);
        check.flags(target);
        check.publish(A14, 15);
        wr_word(c, target + P::IMMOBILIZE_TIME, 15);
        if (!stop_move_sound(c)) return 1;
    }
    check.publish(A14, animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    if (!play_move_sound(c, S::W_SHAWN, S::KICK_T1) || !play_move_sound(c, S::W_SHAWN, S::KICK_T2)) return 1;
    native::hit(queued);
    return m.sequence.recover(c, 20);
}
}
bool register_flip_slam(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_reversal_voice(s); bind_reversal_message(s); bind_sound_effects(s);
    bonus = s("BONUS_MESS"); animation = s("shn_flipslam_anim");
    return ThreeEdgeInput<move, gate, finish, false>::bind(s);
}
}
