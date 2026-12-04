#include "../watcher_sequence.h"
#include "game/fast_walk.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    const unsigned circle[] = {G::J_AWAY, G::J_DOWN_AWAY, G::J_DOWN, G::J_DOWN_TOWARD, G::J_TOWARD,
                                G::J_UP_TOWARD, G::J_UP, G::J_UP_AWAY};
    enum Case { clean, busy, mode, lose_mode, wrong, button, last_tick, late, count };
    for (unsigned fighter : {0u,1u,2u,3u,4u,5u,6u,8u}) for (unsigned i = 0; i < count; ++i) {
        const unsigned finish = i == late ? 64 : i == last_tick ? 63 : 10;
        const bool success = i == clean || i == last_tick;
        bool saw_exit = false;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::WRESTLERNUM, fighter);
                s.word(P::PLYRMODE, i == mode ? P::MODE_RUNNING : P::MODE_NORMAL);
                s.word(P::WALK_FAST, i == busy);
                s.word(P::OBJ_CONTROL, 0x5a13);
                wr_long(&s.cpu, s.m.symbol("NEXT_ANN_QUEUE"), s.m.symbol("ANNOUNCE_QUEUE"));
            }
            if (tick == finish && i == lose_mode) s.word(P::PLYRMODE, P::MODE_RUNNING);
            if (success && tick >= finish + 100) s.word(P::WALK_FAST, 0);
            auto edge = tick >= 3 && tick <= 9 ? circle[tick - 3] : tick == finish ? circle[7] : 0u;
            if (i == wrong && tick == 6) edge = G::J_TOWARD;
            if (i == button && tick == 4) edge |= G::B_BLOCK;
            s.edge(edge);
        };
        auto expected = [&](Instance &s, unsigned tick) {
            if (wake == kGspBack) saw_exit = true;
            if (tick != finish) return true;
            return (rd_word(&s.cpu, s.fighter + P::WALK_FAST) == 900) == success &&
                (!success || ((s.cpu.r[A0] == 3) && rd_long(&s.cpu, s.fighter + P::OBJ_YVEL) == (fighter == 6 ? 0x30000u : 0u)));
        };
        const int rc = pair.compare("std_walk_fast", fighter & 1, i, finish + (success ? 115 : 2),
                                    register_fast_walk, inputs, expected, true);
        if (rc || saw_exit != success) return rc ? rc : 2;
    }
    std::printf("%u sequences, %u legacy boundaries and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
