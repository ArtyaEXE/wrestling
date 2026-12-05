#include "game/fighter_motion.h"
#include "game/choke_slide.h"
#include "game/move_sequence.h"

namespace wwf::game {
namespace {
namespace G = eq::game;
namespace P = eq::plyr;
struct Choke { MoveSequence sequence; };
Choke move = {{"und_choke_slide", {G::J_DOWN,G::J_TOWARD,G::B_PUNCH}, {0,G::J_UP | G::J_DOWN,G::J_ALL}, 60,
    {"TAKER::__blk268.lp0.wake","TAKER::lp?270.wake","TAKER::lp?272.wake","TAKER::lp?274.wake1","TAKER::lp?274.wake2"}}};
uint32_t animation;
native::Probe locked("choke slide: locked"), mode("choke slide: blocked mode"), dying("choke slide: dying"),
    blocked("choke slide: opponent unavailable"), queued("choke slide: queued");
int gate(gsp_t *c, const Choke &m, uint32_t) { return m.sequence.listen(c); }
int finish(gsp_t *c, const Choke &m, uint32_t fighter)
{
    const MoveInputCheck check(c);
    if (check.animation_locked(fighter)) { native::hit(locked); return m.sequence.restart(c); }
    const auto fighter_mode = fighter_word(c, fighter, FighterWord::mode);
    check.publish(A0, fighter_mode);
    if (check.equal(fighter_mode, P::MODE_ONTURNBKL) || check.equal(fighter_mode, P::MODE_RUNNING)) {
        native::hit(mode); return m.sequence.restart(c);
    }
    if (check.read_word(fighter + P::I_WILL_DIE, A14)) { native::hit(dying); return m.sequence.restart(c); }
    const auto opponent = opponent_mode(c, fighter);
    check.publish(A0, opponent);
    for (const auto mode : {P::MODE_ONGROUND, P::MODE_DEAD, P::MODE_HEADHELD, P::MODE_CHOKING}) {
        if (check.equal(opponent, mode)) { native::hit(blocked); return m.sequence.restart(c); }
    }
    check.publish(A14, animation);
    check.flags(animation);
    wr_long(c, fighter + P::SPECIAL_MOVE_ADDR, animation);
    native::hit(queued);
    return m.sequence.recover(c, 20);
}
}
bool register_choke_slide(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_process_ptrs(s);
    animation = s("und_sliding_choke_anim");
    return ThreeEdgeInput<move, gate, finish>::bind(s);
}
}
