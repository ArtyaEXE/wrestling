#include "../watcher_sequence.h"
#include "game/sliding_moves.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { clean, opponent_ground, opponent_dead, holding, held, prone, dead, locked, getting_up,
                moving_away, bad_stick, extra_button, last_tick, deadline, pending, count };
    for (bool shawn : {false, true}) for (unsigned side : {0u, 1u}) for (unsigned i = 0; i < count; ++i) {
        const char *name = shawn ? "shn_sliding_kicktoss" : "rzr_sliding_rug";
        const auto finish = i == last_tick ? 62u : i == deadline ? 63u : 7u;
        const bool success = i == clean || i == last_tick || (i == opponent_ground && !shawn);
        const auto retry = finish + (success ? 22 : 3);
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                const uint32_t mode = i == holding ? P::MODE_HEADHOLD : i == held ? P::MODE_HEADHELD :
                    i == prone ? P::MODE_ONGROUND : i == dead ? P::MODE_DEAD : P::MODE_NORMAL;
                s.word(P::PLYRMODE, mode);
                s.word(P::ANIMODE, i == locked ? 1u << eq::anim::MODE_UNINT_BIT : 0);
                s.word(P::GETUP_TIME, i == getting_up);
                s.word(P::MOVE_DIR, i == moving_away ? 0xffff : 0);
                s.opponent_word(P::PLYRMODE, i == opponent_ground ? P::MODE_ONGROUND : i == opponent_dead ? P::MODE_DEAD : P::MODE_NORMAL);
            }
            if (i == pending && tick == finish) wr_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR, s.m.symbol(name));
            if (tick == retry) {
                for (auto field : {P::PLYRMODE, P::ANIMODE, P::GETUP_TIME, P::MOVE_DIR}) s.word(field, 0);
                s.opponent_word(P::PLYRMODE, P::MODE_NORMAL);
                wr_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR, 0);
            }
            const auto edge = tick == 3 || tick == retry || tick == retry + 1 ? G::J_TOWARD :
                tick == 4 ? (i == bad_stick ? G::J_DOWN_TOWARD : G::J_TOWARD) :
                tick == finish ? G::B_KICK | G::J_AWAY | (i == extra_button ? G::B_BLOCK : 0) :
                tick == retry + 2 ? G::B_KICK : 0;
            s.edge(edge);
        };
        auto expected = [&](Instance &s, unsigned tick) {
            if (tick != finish && tick != retry + 2) return true;
            const bool expect = tick != finish || success;
            return (s.cpu.r[A0] == 20) == expect && (!expect ||
                rd_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR) == s.m.symbol(shawn ? "shn_sliding_kicktoss_anim" : "rzr_sliding_rug_anim"));
        };
        const int rc = pair.compare(name, side, i, retry + 22, register_sliding_moves, inputs, expected);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
