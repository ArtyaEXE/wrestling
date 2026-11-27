#include "../screen_process.h"
#include "cpu/gsp.h"

int check_slide_lifetime()
{
    using namespace screen_bench;
    for (unsigned mask=0; mask<4; ++mask) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("ZIP_HIM_ON")) return 2;
            auto sprite=run.core.peek32(run.sym("OBJLST"));
            for (auto slot : {P::PA8,P::PA9,P::PA10}) {
                if (!sprite) return 2;
                run.core.poke32(run.parent+slot,sprite);
                sprite=run.core.peek32(sprite);
            }
            const auto data=run.parent+P::PDATA;
            run.core.poke32(data+0x100,mask&1 ? 0x150000u : 0);
            run.core.poke32(data+0x120,0x1200000u);
            run.core.poke32(data+0x140,mask&2 ? 0xf8000000u : 0);
            const auto wake=run.sym("LIFEBAR::NOTHING_IN_A9.wake");
            unsigned waits=0;
            std::vector<Process::Tick> trace;
            for (unsigned i=0; i<28; ++i) {
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) return 1;
                if (trace.back()[1]==wake && trace.back()[2]==1) ++waits;
            }
            bool active=false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (waits!=24 || active) return cpp ? 1 : 2;
            if (!cpp) expected=std::move(trace);
            else if (!gsp_native_find(wake)->calls || !gsp_native_find(run.sym("ZIP_HIM_ON"))->calls) return 1;
        }
    }
    std::puts("Four end-of-match slides matched through 24 ticks and return to their parent");
    return 0;
}
