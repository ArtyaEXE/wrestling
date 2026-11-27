#include "../screen_process.h"
#include "cpu/gsp.h"

int check_match_lifetime()
{
    using namespace screen_bench;
    for (unsigned mode : {0u,1u,2u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("announce_match")) return 2;
            run.word(run.sym("PSTATUS"),1);
            run.word(run.sym("match_cnt"),mode==0 ? 100 : mode==1 ? 110 : 345);
            run.word(run.sym("belt_type"),mode==2);
            run.core.poke32(run.sym("CURRENT_LADDER"),run.sym("LADDER") + (mode ? (eq::progress_asm::FINAL_BATTLE-1)*32 : 0));
            const auto in=run.sym("LIFEBAR::__blk375.onscr_loop.wake"), out=run.sym("LIFEBAR::__blk375.offscr_loop.wake");
            unsigned entered=0, left=0;
            std::vector<Process::Tick> trace;
            for (unsigned i=0; i<140; ++i) {
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) {
                    std::fprintf(stderr,"match lifetime mode %u frame %u wake %08x/%08x\n",mode,i,
                                 unsigned(expected[i][1]),unsigned(trace.back()[1])); return 1;
                }
                if (trace.back()[1]==in && trace.back()[2]==1) ++entered;
                if (trace.back()[1]==out && trace.back()[2]==1) ++left;
            }
            bool active=false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (active || entered!=32 || left!=22) return cpp ? 1 : 2;
            if (!cpp) expected=std::move(trace);
            else if (!gsp_native_find(in)->calls || !gsp_native_find(out)->calls) return 1;
        }
    }
    std::puts("Match introductions and their children matched for 140 scheduler frames in each ladder mode");
    return 0;
}
