#include "../watcher_sequence.h"
#include "game/choke_slide.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { clean, diagonal, run, turnbuckle, locked, dying, prone, dead, held, choking, late, bad_button, count };
    for (unsigned side : {0u,1u}) for (unsigned i = 0; i < count; ++i) {
        const unsigned finish = i == late ? 63 : 7;
        const bool accept = i == clean || i == diagonal;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYRMODE, i == run ? P::MODE_RUNNING : i == turnbuckle ? P::MODE_ONTURNBKL : P::MODE_NORMAL);
                s.word(P::ANIMODE, i == locked ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                s.word(P::I_WILL_DIE, i == dying);
                s.opponent_word(P::PLYRMODE, i == prone ? P::MODE_ONGROUND : i == dead ? P::MODE_DEAD :
                    i == held ? P::MODE_HEADHELD : i == choking ? P::MODE_CHOKING : P::MODE_NORMAL);
            }
            s.edge(tick == 3 ? G::J_DOWN : tick == 4 ? G::J_TOWARD | (i == diagonal ? G::J_DOWN : 0) :
                tick == finish ? G::B_PUNCH | (i == bad_button ? G::B_KICK : 0) : 0);
        };
        auto expect = [&](Instance &s, unsigned tick) {
            return tick != finish || ((s.cpu.r[A0] == 20) == accept &&
                rd_long(&s.cpu,s.fighter + P::SPECIAL_MOVE_ADDR) == (accept ? s.m.symbol("und_sliding_choke_anim") : 0));
        };
        const auto rc = pair.compare("und_choke_slide",side,i,finish+21,register_choke_slide,inputs,expect);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
