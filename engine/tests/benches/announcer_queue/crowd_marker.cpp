#include "../screen_process.h"
#include "cpu/gsp.h"

int check_crowd_marker()
{
    using namespace screen_bench;
    for (unsigned duration : {1u, 2u, 7u, 18u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("CROWD_DUMMY")) return 2;
            const auto flag = run.sym("crowd_dummy_exists"), wake = run.sym("DCSSOUND::CROWD_DUMMY.wake");
            run.word(flag, 0);
            run.core.poke32(run.parent + P::PA9, duration);
            std::vector<Process::Tick> trace;
            bool sleeping = false, expired = false;
            for (unsigned i = 0; i < duration + 5; ++i) {
                if (!run.step({}, trace)) return 2;
                if (cpp && trace.back() != expected[i]) return 1;
                bool active = false;
                for (auto slot = run.core.peek32(run.sym("ACTIVE")); slot; slot = run.core.peek32(slot))
                    if (slot == run.parent) { active = true; break; }
                if (active && trace.back()[1] == wake && run.word(flag) == 1) sleeping = true;
                if (!active && sleeping && !run.word(flag)) expired = true;
            }
            if (!expired) return cpp ? 1 : 2;
            if (!cpp) expected = std::move(trace);
            else if (!gsp_native_find(wake)->calls || !gsp_native_find(run.sym("CROWD_DUMMY"))->calls) return 1;
        }
    }
    std::puts("Four crowd sound markers matched from first dispatch to deletion");
    return 0;
}
