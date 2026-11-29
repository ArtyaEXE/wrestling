#include "../watcher_sequence.h"
#include "game/coffin_finish.h"

int check_input()
{
    using namespace watcher_bench;
    Pair pair;
    if (!pair.init()) return 2;
    enum Case { scroll, at_right, edge, opponent_alive, one_pin, drone, outside, already_pinned,
                victim_far, fighter_far, wrong_input, late, count };
    for (unsigned side : {0u,1u}) for (unsigned i = 0; i < count; ++i) {
        const bool accepted = i == scroll || i == at_right || i == edge;
        const bool scrolling = i == scroll;
        const auto finish = i == late ? 3u + eq::display::TSEC : 7u;
        const auto settled = finish + 15 + (scrolling ? 32 : 0);
        bool ended = false, observed_animation = false;
        const unsigned xmax = eq::ring::RING_X_CENTER + 100;
        auto inputs = [&](Instance &s, unsigned tick) {
            auto sym = [&](const char *n){ return s.m.symbol(n); };
            if (!tick) {
                s.cpu.r[A12] = s.process + eq::mproc::SPRCSIZ - 128;
                s.word(P::PLYR_TYPE, i == drone);
                s.word(P::RING_TIME, i == outside ? 0xffff : 0);
                s.word(P::STATUS_FLAGS, i == already_pinned ? 1u << P::B_DID_PIN : 0u);
                wr_long(&s.cpu,s.fighter + P::OBJ_XPOS,(i == fighter_far ? xmax + 1 : i == edge ? xmax : 900u) << 16);
                wr_long(&s.cpu,s.opponent + P::OBJ_XPOS,(i == victim_far ? xmax + 1 : xmax) << 16);
                s.opponent_word(P::STATUS_FLAGS,P::M_DO_BUCKOFF);
                s.opponent_word(P::PLYRMODE,i == opponent_alive ? P::MODE_NORMAL : P::MODE_DEAD);
                wr_long(&s.cpu,sym("WORLDTLX"), (scrolling ? 1221u : 1222u) << 16);
                wr_word(&s.cpu,sym(side ? "p2pins" : "p1pins"),i == one_pin ? 1 : 2);
                for (auto field : {"in_finish_move","close_the_door","guy_up","guy_in"}) wr_word(&s.cpu,sym(field),9);
                wr_long(&s.cpu,sym("BAKMODS"),s.opponent + eq::mproc::SPRCSIZ);
            }
            if (accepted && tick == settled + 10) wr_word(&s.cpu,sym("finish_completed"),1);
            s.edge(tick == 3 ? G::J_UP : tick == 4 ? (i == wrong_input ? G::J_AWAY : G::J_DOWN) :
                tick == finish ? G::B_PUNCH | G::J_TOWARD : 0);
        };
        auto expected = [&](Instance &s, unsigned tick) {
            auto sym = [&](const char *n){ return s.m.symbol(n); };
            if (wake == kGspBack) ended = true;
            if (!tick) {
                for (auto field : {"in_finish_move","close_the_door","guy_up","guy_in"})
                    if (rd_word(&s.cpu,sym(field))) return false;
            }
            if (tick == finish) return rd_word(&s.cpu,sym("in_finish_move")) == unsigned(accepted);
            if (accepted && tick == settled) {
                observed_animation = true;
                return rd_long(&s.cpu,s.fighter + P::SPECIAL_MOVE_ADDR) == sym("und_2_raise_dead_anim") &&
                       rd_word(&s.cpu,s.opponent + P::STATUS_FLAGS) == P::M_NO_BUCKOFF;
            }
            if (accepted && tick == settled + 10) return ended && !rd_word(&s.cpu,sym("in_finish_move"));
            return true;
        };
        const auto rc = pair.compare("und_finish_move1",side,i,settled+12,register_coffin_finish,inputs,expected,true);
        const bool terminal_rejection = i == drone || i == outside || i == already_pinned || i == victim_far || i == fighter_far;
        if (rc || ended != (accepted || terminal_rejection) || observed_animation != accepted) return rc ? rc : 2;
    }
    // The independently scheduled shaker continues until KIL1C removes its process.
    auto shake_inputs = [](Instance &s, unsigned tick) {
        if (!tick) {
            wr_long(&s.cpu,s.m.symbol("WORLDTLX"),100u << 16);
            wr_long(&s.cpu,s.m.symbol("WORLDTLY"),50u << 16);
            wr_long(&s.cpu,s.m.symbol("BAKMODS"),s.opponent + eq::mproc::SPRCSIZ);
        }
    };
    const auto rc = pair.compare("shake_world",0,0,12,register_coffin_finish,shake_inputs,
        [](Instance &s,unsigned){ return s.cpu.r[A0] == 3; });
    if (rc) return rc;
    std::printf("%u sequences, %u boundaries matched\n",pair.runs,pair.sleeps);
    return 0;
}
