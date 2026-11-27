#include "../screen_process.h"
#include "cpu/gsp.h"

int check_round_lifetime()
{
    using namespace screen_bench;
    for (unsigned round : {1u,3u,4u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("DO_ROUNDS")) return 2;
            run.word(run.sym("current_round"),round);
            const auto in=run.sym("LIFEBAR::LOOP_ROUNDS_ON.wake"), out=run.sym("LIFEBAR::LOOP_ROUNDS_OFF.wake");
            unsigned entered=0, left=0;
            std::vector<Process::Tick> trace;
            for (unsigned i=0; i<65; ++i) {
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) return 1;
                if (trace.back()[1]==in && trace.back()[2]==1) ++entered;
                if (trace.back()[1]==out && trace.back()[2]==1) ++left;
            }
            bool active=false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (active || entered!=20 || left!=20) return cpp ? 1 : 2;
            if (!cpp) expected=std::move(trace);
            else if (!gsp_native_find(in)->calls || !gsp_native_find(out)->calls) return 1;
        }
    }
    std::puts("Round displays matched across entry, button wait, exit and deletion in the scheduler");
    return 0;
}
