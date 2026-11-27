#include "../screen_process.h"
#include "cpu/gsp.h"

int check_shake_lifetime()
{
    using namespace screen_bench;
    for (unsigned duration : {1u,9u,22u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("__blk111#shaker")) return 2;
            run.core.poke32(run.parent+P::PA10,duration);
            run.word(run.sym("__blk111#SHK_ON"),1);
            const auto wake=run.sym("UTIL::__blk111.table_ok.wake");
            unsigned offsets=0;
            std::vector<Process::Tick> trace;
            for (unsigned i=0; i<duration+4; ++i) {
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) return 1;
                if (trace.back()[1]==wake && trace.back()[2]==1) ++offsets;
            }
            bool active=false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (active || offsets!=duration || run.word(run.sym("__blk111#SHK_ON"))!=0) return cpp ? 1 : 2;
            if (!cpp) expected=std::move(trace);
            else if (!gsp_native_find(wake)->calls) return 1;
        }
    }
    std::puts("Camera shakes matched through their last wake and removal in the scheduler");
    return 0;
}
