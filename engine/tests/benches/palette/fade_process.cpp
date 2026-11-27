#include "../screen_process.h"
#include "cpu/gsp.h"

int check_fade_process()
{
    using namespace screen_bench;
    for (const char *entry : {"fade_up", "fade_down", "fade_up_half", "fade_down_half"}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false, true}) {
            Process run;
            if (!run.init(cpp) || !run.restore(entry)) return 2;
            run.core.poke32(run.parent + P::PA10, 0);
            run.core.poke32(run.parent + P::PA11, 37);
            const auto wake = run.sym("PAL::__blk76.empty_pal.wake");
            unsigned ticks = 0;
            bool finished = false;
            std::vector<Process::Tick> frames;
            for (unsigned i = 0; i < 20; ++i) {
                if (!run.step({}, frames)) return 1;
                if (cpp && frames.back() != expected[i]) {
                    std::fprintf(stderr, "%s scheduler divergence on frame %u\n", entry, i);
                    return 1;
                }
                bool active = false;
                for (auto p = run.core.peek32(run.sym("ACTIVE")); p; p = run.core.peek32(p))
                    if (p == run.parent) { active = true; break; }
                if (active && frames.back()[1] == wake) ++ticks;
                if (!active && ticks) finished = true;
            }
            if (!finished || ticks < 6) return cpp ? 1 : 2;
            if (!cpp) expected = std::move(frames);
            else if (!gsp_native_find(wake) || !gsp_native_find(wake)->calls) return 1;
        }
    }
    std::puts("Four palette fades matched vblank, scheduler state and process exit");
    return 0;
}
