#include "../screen_process.h"
#include "cpu/gsp.h"

int check_lifetime()
{
    using namespace screen_bench;
    for (bool second_wind : {false, true}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false, true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("SPECIAL_MESSAGE")) return 2;
            run.core.poke32(run.parent + P::PA8, run.sym(second_wind ? "SECWND09" : "HITCOMBO"));
            run.core.poke32(run.parent + P::PA9, second_wind ? 1 : 2);
            run.core.poke32(run.parent + P::PA10, second_wind ? 0 : 19);
            run.core.poke32(run.parent + P::PA11, 202);
            std::vector<Process::Tick> trace;
            unsigned pauses = 0;
            bool finished = false;
            for (unsigned frame = 0; frame < 110; ++frame) {
                if (!run.step({}, trace)) return cpp ? 1 : 2;
                if (cpp && trace.back() != expected[frame]) {
                    std::fprintf(stderr,"bonus lifetime second wind %u differs at frame %u\n",second_wind,frame);
                    return 1;
                }
                bool active = false;
                for (auto proc = run.core.peek32(run.sym("ACTIVE")); proc; proc = run.core.peek32(proc)) {
                    if (proc == run.parent) active = true;
                    if (run.core.peek32(proc + P::PWAKE) == run.sym("LIFEBAR::__blk233.flsh.wake") &&
                        run.word(proc + P::PTIME) == 2) ++pauses;
                }
                if (!active) finished = true;
            }
            if (!finished || pauses != (second_wind ? 3u : 0u)) {
                std::fprintf(stderr, "bonus lifetime second wind %u, observed %u animation pauses\\n", second_wind, pauses);
                return cpp ? 1 : 2;
            }
            if (cpp && second_wind && !gsp_native_find(run.sym("LIFEBAR::__blk233.flsh.wake"))->calls) return 2;
            if (!cpp) expected = std::move(trace);
        }
    }
    std::puts("Two 110-frame bonus messages matched in the scheduler, including the second wind child");
    return 0;
}
