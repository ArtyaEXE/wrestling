#include "../screen_process.h"
#include "cpu/gsp.h"

int check_lifetime()
{
    using namespace screen_bench;
    for (bool reduced : {false, true}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false, true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("crowd_anim")) return 2;
            run.word(run.sym("reduce_bog"), reduced);
            const auto wake = run.sym("CROWD::__blk5.slp.wake");
            std::vector<Process::Tick> trace;
            for (unsigned frame = 0; frame < 72; ++frame) {
                if (!run.step({}, trace)) return 2;
                if (cpp && trace.back() != expected[frame]) return 1;
            }
            if (run.core.peek32(run.sym("crowd_process")) != run.parent || trace.back()[1] != wake ||
                ((trace.back()[2] > 30000) != reduced)) return cpp ? 1 : 2;
            if (cpp && !reduced && !gsp_native_find(wake)->calls) return 2;
            if (!cpp) expected = std::move(trace);
        }
    }
    std::puts("Two 72-frame crowd processes matched under the real scheduler");
    return 0;
}
