#include "../watcher_sequence.h"
#include "game/spirit_moves.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { direct, diagonal, held, holding, frozen, locked, choking, target_held, dead_process,
                last_tick, late, wrong_direction, count };
    for (bool pull : {false, true}) for (unsigned side : {0u, 1u}) for (unsigned i = 0; i < count; ++i) {
        const auto name = pull ? "TAKER::und_spirit_pull" : "TAKER::und_spirit_push";
        const auto finish = i == last_tick ? 62u : i == late ? 63u : 7u;
        const bool success = i == direct || i == diagonal || i == dead_process || i == last_tick;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYRMODE, i == held ? P::MODE_HEADHELD : i == holding ? P::MODE_HEADHOLD : P::MODE_NORMAL);
                s.word(P::IMMOBILIZE_TIME, i == frozen);
                s.word(P::ANIMODE, i == locked ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                s.word(P::RUN_TIME, 33);
                s.opponent_word(P::PLYRMODE, i == choking ? P::MODE_CHOKING : i == target_held ? P::MODE_HEADHELD : P::MODE_NORMAL);
                wr_word(&s.cpu, s.process + P::PLYRMODE, i == dead_process ? P::MODE_DEAD : P::MODE_RUNNING);
            }
            const auto dir = pull != (i == wrong_direction) ? G::J_AWAY : G::J_TOWARD;
            s.edge(tick == 3 ? G::J_DOWN : tick == 4 ? dir | (i == diagonal ? G::J_UP : 0) :
                tick == finish ? G::B_KICK | G::J_AWAY : 0);
        };
        auto expect = [&](Instance &s, unsigned tick) {
            if (tick != finish) return true;
            return (s.cpu.r[A0] == 180) == success && rd_word(&s.cpu, s.fighter + P::RUN_TIME) == (success ? 0u : 33u) &&
                rd_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR) == (success ? s.m.symbol(pull ? "und_spirit_pull_anim" : "und_spirit_push_anim") : 0u) &&
                rd_word(&s.cpu, s.process + P::PLYRMODE) == (i == dead_process ? P::MODE_DEAD : success ? P::MODE_NORMAL : P::MODE_RUNNING);
        };
        const int rc = pair.compare(name, side, i, finish + (success ? 181 : 2), register_spirit_moves, inputs, expect);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
