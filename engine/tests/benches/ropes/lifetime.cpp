#include "../screen_process.h"
#include "cpu/gsp.h"
#include <cstdlib>

int check_lifetime()
{
    using namespace screen_bench;
    namespace R=eq::ropes_asm;
    constexpr unsigned save_frame = 12, last_frame = 72;
    constexpr auto snapshot = "rope-lifetime.state";
    for (unsigned bank=0;bank<4;++bank) {
        std::vector<Process::Tick> expected;
        for (unsigned mode=0;mode<3;++mode) {
            const bool cpp = mode != 0, resume = mode == 2;
            Process run;
            if (!run.init(cpp,true) || !run.restore("rope")) return 2;
            if (resume) {
                if (!run.core.load_state(snapshot)) return 2;
            } else {
                run.core.poke32(run.parent+P::PA11,bank);
                run.word(run.sym("reduce_bog"),0);
            }
            const auto tick=run.sym("ROPES::__blk1.main_loop.wake"), change=run.sym("new_command_wake");
            const char *orders[]={"front_bounceud3_t","back_bounceud3_t","side_bounceud3_t","side_bounceud3_t"};
            std::vector<Process::Tick> trace;
            unsigned live=0,animated=0;
            for (unsigned frame=resume ? save_frame+1 : 0;frame<last_frame;++frame) {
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
                if (!cpp && frame==save_frame && !run.core.save_state(snapshot)) return 2;
            }
            if (!live || !animated || (cpp && (!gsp_native_find(tick)->calls || (!resume && !gsp_native_find(change)->calls)))) return 2;
            if (cpp) {
                const auto report = run.core.native_report();
                const std::string label = "rope bank: resumed from task data";
                const auto at = report.find(label);
                if (at == std::string::npos || std::strtoul(report.c_str()+at+label.size(),nullptr,10) < live ||
                    run.core.used_virtual_cpu()) {
                    std::fprintf(stderr,"rope bank %u mode %u did not complete %u live frames through direct wakes\n",
                                 bank,mode,live); return 1;
                }
            }
            if (!cpp) expected=std::move(trace);
        }
    }
    std::puts("Four 72-frame rope banks and four 59-frame original snapshot continuations matched");
    return 0;
}
