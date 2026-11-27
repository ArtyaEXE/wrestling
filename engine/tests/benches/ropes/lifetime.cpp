#include "../screen_process.h"
#include "cpu/gsp.h"

int check_lifetime()
{
    using namespace screen_bench;
    namespace R=eq::ropes_asm;
    for (unsigned bank=0;bank<4;++bank) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("rope")) return 2;
            run.core.poke32(run.parent+P::PA11,bank);
            run.word(run.sym("reduce_bog"),0);
            const auto tick=run.sym("ROPES::__blk1.main_loop.wake"), change=run.sym("new_command_wake");
            const char *orders[]={"front_bounceud3_t","back_bounceud3_t","side_bounceud3_t","side_bounceud3_t"};
            std::vector<Process::Tick> trace;
            unsigned live=0,animated=0;
            for (unsigned frame=0;frame<72;++frame) {
                if (frame==8) {
                    run.core.poke32(run.parent+P::PDATA,run.sym(orders[bank]));
                    run.core.poke32(run.parent+P::PWAKE,change); run.word(run.parent+P::PTIME,1);
                }
                if (!run.step({},trace)) return cpp ? 1 : 2;
                if (cpp && trace.back()!=expected[frame]) {
                    std::fprintf(stderr,"rope bank %u differs at scheduler frame %u\n",bank,frame); return 1;
                }
                live+=trace.back()[1]==tick;
                animated+=frame>8 && run.word(run.parent+R::PDBLKSTART+R::PD_SQCNT)>0;
            }
            if (!live || !animated || (cpp && (!gsp_native_find(tick)->calls || !gsp_native_find(change)->calls))) return 2;
            if (!cpp) expected=std::move(trace);
        }
    }
    std::puts("Four 72-frame rope banks matched under the scheduler after creation and a bouncing script");
    return 0;
}
