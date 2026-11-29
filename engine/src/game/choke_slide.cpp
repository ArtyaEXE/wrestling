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
int gate(gsp_t *c, const Choke &m) { return m.sequence.listen(c); }
int finish(gsp_t *c, const Choke &m)
{
    auto &r = c->r;
    r[A0] = rd_word(c, r[A8] + P::ANIMODE);
    set_result_flags(c, r[A0]);
    c->z = !(r[A0] & (1u << eq::anim::MODE_UNINT_BIT));
    if (!c->z) { native::hit(locked); return m.sequence.restart(c); }
    r[A0] = rd_word(c, r[A8] + P::PLYRMODE);
    if (!gsp_sub(c, r[A0], P::MODE_ONTURNBKL, 0) || !gsp_sub(c, r[A0], P::MODE_RUNNING, 0)) {
        native::hit(mode); return m.sequence.restart(c);
    }
    r[A14] = rd_word(c, r[A8] + P::I_WILL_DIE);
    set_result_flags(c, r[A14]);
    if (r[A14]) { native::hit(dying); return m.sequence.restart(c); }
    std::swap(r[A13], r[A8]);
    { const Frame frame(c); get_opp_plyrmode(c); }
    std::swap(r[A13], r[A8]);
    for (const auto opponent_mode : {P::MODE_ONGROUND, P::MODE_DEAD, P::MODE_HEADHELD, P::MODE_CHOKING}) {
        if (!gsp_sub(c, r[A0], opponent_mode, 0)) { native::hit(blocked); return m.sequence.restart(c); }
    }
    r[A14] = animation;
    set_result_flags(c, animation);
    wr_long(c, r[A8] + P::SPECIAL_MOVE_ADDR, animation);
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
