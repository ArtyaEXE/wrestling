#include "../watcher_sequence.h"
#include "game/swirl_kick.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { kick, knee, reversal, dying, frozen, frozen_knee, locked, getting_up, dead, deadline, diagonal, count };
    for (unsigned side : {0u,1u}) for (unsigned i = 0; i < count; ++i) {
        const unsigned finish = i == deadline ? 63 : 7;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYRMODE, i == knee || i == frozen_knee ? P::MODE_HEADHOLD : i == reversal || i == dying ? P::MODE_HEADHELD :
                    i == dead ? P::MODE_DEAD : P::MODE_NORMAL);
                s.word(P::ANIMODE, i == locked ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                s.word(P::GETUP_TIME, i == getting_up);
                s.word(P::IMMOBILIZE_TIME, i == frozen || i == frozen_knee);
                s.word(P::I_WILL_DIE, i == dying);
                wr_long(&s.cpu,s.m.symbol("PCNT"),0x10004);
            }
            s.edge(tick == 3 ? G::J_DOWN : tick == 4 ? G::J_TOWARD | (i == diagonal ? G::J_DOWN : 0) :
                tick == finish ? G::B_KICK | G::J_AWAY : 0);
        };
        auto expect = [&](Instance &s, unsigned tick) {
            if (i == knee && tick == finish + 5) return rd_long(&s.cpu,s.fighter + P::OBJ_YVEL) == 0x40000;
            if (tick != finish) return true;
            const auto move = rd_long(&s.cpu,s.fighter + P::SPECIAL_MOVE_ADDR);
            if (i == knee) return s.cpu.r[A0] == 5 && move == s.m.symbol("shn_flying_kick_anim") &&
                rd_long(&s.cpu,s.process + P::SPECIAL_DAMAGE_TIME) == 0x10018 &&
                rd_word(&s.cpu,s.opponent + P::DELAY_METER) == 360;
            return move == (i == kick || i == reversal || i == diagonal ? s.m.symbol("shn_super_speedkick_anim") : 0u);
        };
        const int rc = pair.compare("shn_swirl_speedkick", side, i, finish + 26, register_swirl_kick, inputs, expect);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
