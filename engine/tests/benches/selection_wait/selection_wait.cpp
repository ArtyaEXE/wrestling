#include "../screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

int check_selection_wait()
{
    using namespace screen_bench;
    struct Case {
        const char *entry;
        int waiting, active, old, exit, remaining, total, round, score, entered;
    };
    const Case cases[] = {{"select_screen"},
                          {"buyin_select"},
                          {"SELECT::waitloop.wake", 3, 1},
                          {"SELECT::waitloop.wake", -1, 0, 1},
                          {"SELECT::waitloop.wake", 2},
                          {"SELECT::__blk199.final_waitloop.wake", 0, 1, 0, 0, 2},
                          {"SELECT::__blk199.final_waitloop.wake", 0, 0, 0, 0, 2},
                          {"SELECT::__blk199.final_waitloop.wake", 0, 0, 0, 1, 5},
                          {"pin_speed_in_case"},
                          {"pin_speed_in_case", 0, 0, 0, 0, 0, 1, 3},
                          {"pin_speed_in_case", 0, 0, 0, 0, 0, 1, 1, 0},
                          {"pin_speed_in_case", 0, 0, 0, 0, 0, 1, 1, 12},
                          {"pin_speed_in_case", 0, 0, 0, 0, 0, 1, 1, 12, 1},
                          {"SELECT::are_we_waiting3.wake"}};
    std::vector<std::vector<Process::Tick>> references;
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp))
            return 2;
        size_t index = 0;
        for (unsigned player : {0u, 1u})
            for (const auto &test : cases) {
                if (!run.restore(test.entry))
                    return 2;
                auto *hook = gsp_native_find(run.sym(test.entry));
                const auto calls = hook ? hook->calls : 0;

                run.word(run.sym("are_we_waiting_f"), test.waiting);
                run.word(run.sym("active_flag"), test.active);
                run.word(run.sym("OLD_PSTATUS"), test.old);
                run.word(run.sym("blow_out"), test.exit);
                run.word(run.sym("total_matches"), test.total);
                run.word(run.sym("current_round"), test.round);
                run.core.poke32(run.sym("MATCH_TIMERS") + 32 * player, test.score);
                run.core.poke32(run.sym("entered_inits") + 48 * player, test.entered);
                run.core.poke32(run.parent + P::PA8, test.remaining);
                run.core.poke32(run.parent + P::PA10, player);
                std::vector<Process::Tick> trace;
                for (int i = 0; i < 12; ++i)
                    if (!run.step({}, trace))
                        return 1;
                if (!cpp)
                    references.push_back(std::move(trace));
                else if (trace != references[index] || !hook || hook->calls == calls) {
                    const auto diff = std::mismatch(trace.begin(), trace.end(), references[index].begin());
                    std::fprintf(stderr, "selection %s player=%u first different frame=%zu\n", test.entry, player,
                                 size_t(diff.first - trace.begin()) + 1);
                    return 1;
                }
                ++index;
            }
    }
    std::puts("28 selection screen, wait and pin-time paths matched through the scheduler");
    return 0;
}
