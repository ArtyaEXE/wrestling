#include "../screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

namespace {
int check_name_queue()
{
    using namespace screen_bench;
    for (unsigned situation = 0; situation < 3; ++situation) {
        std::vector<Process::Tick> reference;
        for (bool cpp : {false, true}) {
            Process run;
            const char *entry = "SELECT::__blk199.wait.wake1";
            if (!run.init(cpp, true) || !run.restore(entry)) return 2;
            const auto first = run.sym("ANNOUNCE_QUEUE"), head = run.sym("CURRENT_ANN_QUEUE"), tail = run.sym("NEXT_ANN_QUEUE");
            const auto speech = run.sym("SPEECH_STARTED");
            const auto record = run.parent + P::PDATA;
            run.core.poke32(run.sym("ACTIVE"), run.parent);
            run.core.poke32(run.parent, 0);
            run.core.poke32(run.parent + P::PA8, record);
            run.word(record, 0);
            run.word(record + 16, 4);
            run.word(speech, situation == 2);
            run.core.poke32(head, first);
            run.core.poke32(tail, first + (situation == 1 ? 16 : 0));
            std::vector<Process::Tick> trace;
            for (unsigned frame = 0; frame < 6; ++frame) {
                if (!run.step({}, trace) || (cpp && run.core.used_virtual_cpu())) return 2;
                if (frame == 0 && situation == 0 &&
                    (run.core.peek32(tail) != first + 16 || run.word(speech) != 1 ||
                     run.core.peek32(run.parent + P::PWAKE) != run.sym("SELECT::__blk199.wait.wake2"))) return 1;
            }
            const auto expected_tail = first + (situation == 2 ? 0 : 16);
            if (run.core.peek32(head) != first || run.core.peek32(tail) != expected_tail ||
                run.word(speech) != (situation == 2)) {
                std::fprintf(stderr, "Selection name changed the expected queue state in situation %u\n", situation);
                return 1;
            }
            if (!cpp) reference = std::move(trace);
            else if (trace != reference) {
                std::fprintf(stderr, "Selection name queue situation %u differs\n", situation);
                return 1;
            }
        }
    }
    std::puts("Selection name matched with an empty queue, a pending clip and an active announcement");
    return 0;
}
}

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
    return check_name_queue();
}
