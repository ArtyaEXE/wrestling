#include "../watcher_sequence.h"
#include "game/flip_slam.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { clean, holding, held, dying, immobilized, free_frozen, no_interrupt, getting_up, last_tick, late, diagonal, count };
    for (unsigned side : {0u,1u}) for (unsigned i = 0; i < count; ++i) {
        const unsigned finish = i == last_tick ? 32 : i == late ? 33 : 7;
        const bool accept = i == clean || i == holding || i == held || i == last_tick || i == free_frozen;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYRMODE, i == holding || i == immobilized ? P::MODE_HEADHOLD :
                    i == held || i == dying ? P::MODE_HEADHELD : P::MODE_NORMAL);
                s.word(P::I_WILL_DIE, i == dying);
                s.word(P::IMMOBILIZE_TIME, i == immobilized || i == free_frozen);
                s.word(P::GETUP_TIME, i == getting_up);
                s.word(P::ANIMODE, i == no_interrupt ? 1u << eq::anim::MODE_UNINT_BIT : 0);
            }
            s.edge(tick == 3 ? G::J_UP : tick == 4 ? (i == diagonal ? G::J_UP_TOWARD : G::J_TOWARD) :
                tick == finish ? G::B_SPUNCH | G::J_AWAY : 0);
        };
        auto expect = [&](Instance &s, unsigned tick) {
            if (tick != finish) return true;
            const auto target = i == held ? s.opponent + eq::mproc::SPRCSIZ : s.opponent;
            return (s.cpu.r[A0] == 20) == accept &&
                rd_word(&s.cpu, target + P::IMMOBILIZE_TIME) == (i == held || i == holding ? 15u : 0u) &&
                rd_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR) == (accept ? s.m.symbol("shn_flipslam_anim") : 0);
        };
        const auto rc = pair.compare("shn_flipslam",side,i,finish+21,register_flip_slam,inputs,expect);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
