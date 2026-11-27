#include "../screen_process.h"
#include "cpu/gsp.h"

int check_lifetime()
{
    using namespace screen_bench;
    for (unsigned players : {0u,3u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("meters")) return 2;
            run.core.poke32(run.parent+P::PA8,0);
            run.core.poke32(run.parent+P::PA9,1);
            run.word(run.sym("PSTATUS"),players);
            run.word(run.sym("GAMSTATE"),eq::game::INGAME);
            run.word(run.sym("p1winstreak"),7);
            run.word(run.sym("p2winstreak"),31);
            const auto wake=run.sym("LIFEBAR::__blk211.ok.wake");
            std::vector<Process::Tick> trace;
            unsigned sleeps=0;
            for (unsigned frame=0; frame<120; ++frame) {
                if (!run.step({},trace)) return cpp ? 1 : 2;
                if (cpp && trace.back()!=expected[frame]) {
                    std::fprintf(stderr,"meters with player mask %u differed at frame %u\n",players,frame); return 1;
                }
                sleeps += trace.back()[1]==wake && trace.back()[2]==1;
            }
            if (!sleeps || (cpp && !gsp_native_find(wake)->calls)) return 2;
            if (!cpp) expected=std::move(trace);
        }
    }
    std::puts("Two 120-frame meter processes matched with their announcer running in the scheduler");
    return 0;
}
