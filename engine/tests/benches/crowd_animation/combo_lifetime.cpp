#include "../screen_process.h"
#include "cpu/gsp.h"

int check_combo_lifetime()
{
    using namespace screen_bench;
    for (bool sound : {false,true}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            const char *name = sound ? "DO_COMBO_SOUND" : "FLASH_COMBO";
            if (!run.init(cpp) || !run.restore(name)) return 2;
            const auto sprite = run.core.peek32(run.sym("OBJLST"));
            if (!sprite) return 2;
            run.core.poke32(run.parent + P::PA8, sprite);
            const auto wake = run.sym(sound ? "LIFEBAR::DO_COMBO_SOUND.wake" : "LIFEBAR::DO_COMBO_FLASH_AGAIN.wake");
            std::vector<Process::Tick> trace;
            unsigned sleeps = 0;
            for (unsigned i = 0; i < (sound ? 29u : 160u); ++i) {
                if (!run.step({}, trace)) return 2;
                if (cpp && trace.back() != expected[i]) return 1;
                if (trace.back()[1] == wake && trace.back()[2] == (sound ? 25u : 20u)) ++sleeps;
            }
            if (sleeps < (sound ? 1u : 2u)) return cpp ? 1 : 2;
            if (!cpp) expected = std::move(trace);
            else if (!gsp_native_find(wake)->calls || !gsp_native_find(run.sym(name))->calls) return 1;
        }
    }
    std::puts("Combo flash replay and delayed sound matched in the scheduler");
    return 0;
}
