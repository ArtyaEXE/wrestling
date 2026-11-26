#include "../screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

int check_credit_screen()
{
    using namespace screen_bench;
    struct Case {
        const char *entry;
        bool existing, blank, scaling;
        unsigned caller, ticks, press, frames;
    };
    const Case cases[] = {{"CRD_SCRN", false, false, false, 1, 0, 0, 15},
                          {"CRD_SCRN2", false, false, false, 1, 0, 0, 15},
                          {"CRD_SCRN", true, false, false, 1, 0, 0, 7},
                          {"CRD_SCRN2", true, true, false, 0, 0, 0, 2},
                          {"CRD_SCRN2", true, true, false, 1, 0, 0, 2},
                          {"CRD_SCRN2", true, false, true, 1, 0, 0, 2},
                          {"AUDIT::__blk8.cont.wake", false, false, false, 0, 0, 0, 4},
                          {"AUDIT::__blk8.lp.wake", false, false, false, 0, 2, 0, 8},
                          {"AUDIT::__blk8.lp.wake", false, false, false, 1, 2, 0, 5},
                          {"AUDIT::__blk8.lp.wake", false, false, false, 0, 5, 2, 12},
                          {"AUDIT::__blk8.lp.wake", false, false, false, 1, 5, 2, 6},
                          {"AUDIT::__blk8.lp1.wake", false, false, false, 0, 2, 0, 12},
                          {"AUDIT::__blk8.lp1.wake", false, false, false, 1, 5, 2, 12},
                          {"CRD_SCRN", false, false, false, 0, 0, 80, 88},
                          {"CRD_SCRN2", false, false, false, 1, 0, 80, 88}};
    std::vector<std::vector<Process::Tick>> references;
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp))
            return 2;
        size_t index = 0;
        for (const auto &test : cases) {
            if (!run.restore(test.entry))
                return 2;
            auto *hook = gsp_native_find(run.sym(test.entry));
            const auto calls = hook ? hook->calls : 0;

            if (test.existing)
                run.word(run.other + P::PROCID, eq::game::CP_PID1);
            run.word(eq::gsp::HEBLNK, test.blank ? 0 : eq::display::HEBLNKINIT);
            run.word(run.sym("dtype"), test.scaling ? 0xffff : 0);
            run.word(run.sym("SHOW_CRD_FLAG"), 1);
            run.core.poke32(run.parent + P::PA10, test.caller);
            run.core.poke32(run.parent + P::PA11, test.ticks);
            std::vector<Process::Tick> trace;
            for (unsigned frame = 1; frame <= test.frames; ++frame) {
                ArcadeInput input{};
                if (frame == test.press)
                    input.player[1] = BTN_PUNCH;
                if (!run.step(input, trace))
                    return 1;
            }
            if (!cpp)
                references.push_back(std::move(trace));
            else if (trace != references[index] || !hook || hook->calls == calls) {
                const auto diff = std::mismatch(trace.begin(), trace.end(), references[index].begin());
                std::fprintf(stderr, "credit page %s caller=%u press=%u first different frame=%zu\n", test.entry,
                             test.caller, test.press, size_t(diff.first - trace.begin()) + 1);
                return 1;
            }
            ++index;
        }
    }
    std::puts("15 credit page paths matched including both wipes, button and timeout exits, and attract restart");
    return 0;
}
