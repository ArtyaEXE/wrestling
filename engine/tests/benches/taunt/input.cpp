#include "../watcher_sequence.h"
#include "game/taunt.h"

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }

namespace {
using namespace watcher_bench;
bool bind(const SymbolLookup &sym, std::string &error)
{
    return register_anim(sym, error) && register_taunt(sym, error);
}
}

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    constexpr unsigned circle[] = {G::J_UP,G::J_UP_TOWARD,G::J_TOWARD,G::J_DOWN_TOWARD,
        G::J_DOWN,G::J_DOWN_AWAY,G::J_AWAY,G::J_UP_AWAY};
    enum Case { clean, drone, first_release, last_release, wrong, loss_of_block, no_block, dead, last_tick, late, count };
    for (unsigned id : {0u,1u,2u,3u,4u,5u,6u,8u}) for (unsigned i = 0; i < count; ++i) {
        const unsigned finish = i == last_tick ? 63 : i == late ? 64 : 10;
        const bool accept = i == clean || i == last_tick;
        bool exited = false;
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYR_TYPE, i == drone);
                s.word(P::WRESTLERNUM, id);
                s.word(P::PLYRMODE, i == no_block ? P::MODE_NORMAL : P::MODE_BLOCK);
                s.opponent_word(P::PLYRMODE, i == dead ? P::MODE_DEAD : P::MODE_NORMAL);
            }
            if (tick == finish && i == loss_of_block) s.word(P::PLYRMODE, P::MODE_NORMAL);
            const bool release = (i == first_release && tick == 3) || (i == last_release && tick == finish);
            s.word(P::BUT_VAL_CUR, release ? 0 : G::B_BLOCK >> 4);
            unsigned edge = tick >= 3 && tick <= 9 ? circle[tick - 3] : tick == finish ? circle[7] : 0;
            if (tick == 5 && i == wrong) edge = G::J_DOWN;
            s.edge(edge | G::B_BLOCK);
        };
        auto expected = [&](Instance &s, unsigned tick) {
            if (wake == kGspBack) exited = true;
            if (tick != finish) return true;
            return (rd_word(&s.cpu, s.fighter + P::RISK) & 0xffff) == (accept ? 0x82d0u : 0u);
        };
        const int rc = pair.compare("std_taunt", id & 1, i, finish + 1, bind, inputs, expected, true);
        if (rc || exited != (accept || i == drone)) return rc ? rc : 2;
    }
    std::printf("%u sequences, %u legacy boundaries and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
