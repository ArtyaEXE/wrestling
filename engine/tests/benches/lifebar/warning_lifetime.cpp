#include "../screen_process.h"
#include "cpu/gsp.h"

int check_warning_lifetime()
{
    using namespace screen_bench;
    for (bool early : {false,true}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("flash_obj")) return 2;
            const auto player = run.core.peek32(run.sym("process_ptrs")), opponent = run.core.peek32(run.sym("process_ptrs")+32);
            if (!player || !opponent) return 2;
            run.core.poke32(run.parent+P::PA10,0);
            run.core.poke32(run.parent+P::PDATA,player);
            run.word(player+eq::plyr::CLOSEST_NUM,1);
            run.word(player+eq::plyr::PLYRMODE,0); run.word(opponent+eq::plyr::PLYRMODE,0);
            const auto wake = run.sym("LIFEBAR::__blk365.lp.wake1");
            std::vector<Process::Tick> trace;
            unsigned red_waits = 0;
            for (unsigned i=0; i < (early ? 34u : 228u); ++i) {
                if (early && i == 18) run.word(opponent+eq::plyr::PLYRMODE,eq::plyr::MODE_DEAD);
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) return 1;
                if (trace.back()[1]==wake && trace.back()[2]==7) ++red_waits;
            }
            bool active = false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (active || red_waits != (early ? 2u : 20u)) {
                std::fprintf(stderr,"danger early %d active %d red waits %u\n",early,active,red_waits);
                return cpp ? 1 : 2;
            }
            if (!cpp) expected=std::move(trace);
            else if (!gsp_native_find(wake)->calls || !gsp_native_find(run.sym("flash_obj"))->calls) return 1;
        }
    }
    std::puts("Low-health warning matched through expiry and opponent death in the scheduler");
    return 0;
}
