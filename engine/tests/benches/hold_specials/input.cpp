#include "../watcher_sequence.h"
#include "game/hold_specials.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    pair.verify_direct_wakes = true;
    if (!pair.init()) return 2;
    enum Case { holding, held, escaped, acquired, normal, diagonal, bad_start, extra_button, last_tick, late, pending, count };
    for (bool salt : {false, true}) for (unsigned side : {0u, 1u}) for (unsigned i = 0; i < count; ++i) {
        const auto name = salt ? "yok_salt_throw" : "dnk_hdhold_buzz";
        const auto finish = i == last_tick ? 62u : i == late ? 63u : 7u;
        const bool success = i == holding || i == acquired || i == diagonal || i == last_tick || (salt && (i == escaped || i == held));
        auto inputs = [&](Instance &s, unsigned tick) {
            if (!tick) {
                s.word(P::PLYRMODE, i == normal ? P::MODE_NORMAL : i == held || i == acquired ? P::MODE_HEADHELD : P::MODE_HEADHOLD);
                const auto ch = s.m.symbol("WHICH_CHANNEL");
                wr_long(&s.cpu, ch, s.m.symbol("chan1pri"));
                wr_long(&s.cpu, ch + 32, s.m.symbol("chan2pri"));
                wr_word(&s.cpu, ch + 64, 0x1234);
                wr_word(&s.cpu, s.m.symbol("ENDLESS_SOUND"), 1);
            }
            if (tick == finish) {
                if (i == escaped) s.word(P::PLYRMODE, P::MODE_NORMAL);
                if (i == acquired) s.word(P::PLYRMODE, P::MODE_HEADHOLD);
                if (i == pending) wr_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR, s.m.symbol(name));
            }
            s.edge(tick == 3 ? (i == bad_start ? G::J_DOWN_AWAY : G::J_DOWN) :
                tick == 4 ? G::J_TOWARD | (i == diagonal ? G::J_UP : 0) :
                tick == finish ? G::B_PUNCH | G::J_AWAY | (i == extra_button ? G::B_BLOCK : 0) : 0);
        };
        auto expected = [&](Instance &s, unsigned tick) {
            if (tick != finish) return true;
            return (s.cpu.r[A0] == 120) == success && rd_word(&s.cpu, s.m.symbol("ENDLESS_SOUND")) == (success ? 0u : 1u) &&
                (!success || rd_long(&s.cpu, s.fighter + P::SPECIAL_MOVE_ADDR) == s.m.symbol(salt ? "yok_4_salt_anim" : "dnk_4_buzz_anim"));
        };
        const int rc = pair.compare(name, side, i, finish + (success ? 121 : 2), register_hold_specials, inputs, expected);
        if (rc) return rc;
    }
    std::printf("%u sequences, %u legacy sleeps and %u direct runs matched\n",
                pair.runs, pair.sleeps, pair.direct_runs);
    return 0;
}
