#include "../screen_process.h"
#include "cpu/gsp.h"

int check_lifetime()
{
    using namespace screen_bench;
    namespace W=eq::wrestle2_asm;
    for (unsigned side : {0u,1u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("getup_meter")) return 2;
            const auto wrestler=run.sym("SPRCSTR")+eq::mproc::SPRCSIZ;
            run.core.poke32(run.sym("process_ptrs")+32*side,wrestler);
            run.core.poke32(run.parent+P::PA9,side);
            run.core.poke32(run.parent+P::PA10,side);
            run.word(wrestler+eq::plyr::PLYR_TYPE,eq::plyr::PTYPE_PLAYER);
            run.word(wrestler+eq::plyr::PLYRNUM,side);
            run.word(wrestler+eq::plyr::PLYRMODE,0);
            run.core.poke32(wrestler+eq::plyr::WHOHITME,wrestler);
            run.word(wrestler+eq::plyr::COMBO_COUNT,0);
            const auto visible=run.sym("WRESTLE2::__blk224.dont_bother.wake");
            const auto hidden=run.sym("WRESTLE2::__blk224.cont.wake");
            run.core.poke32(run.sym(side ? "p2dufus_msg_flags" : "p1dufus_msg_flags"),2);
            run.word(run.sym(side ? "p2winstreak" : "p1winstreak"),0);
            unsigned on=0, off=0, suspended=0;
            std::vector<Process::Tick> trace;
            for (unsigned frame=0; frame<340; ++frame) {
                if (frame==12) {
                    run.word(wrestler+eq::plyr::DELAY_METER,0);
                    run.word(wrestler+eq::plyr::GETUP_TIME,120);
                }
                if (frame==140) run.word(wrestler+eq::plyr::GETUP_TIME,0);
                if (!run.step({},trace)) { std::fprintf(stderr,"recovery stopped at frame %u side %u cpp %d\n",frame,side,cpp); return cpp ? 1 : 2; }
                if (cpp && trace.back()!=expected[frame]) {
                    std::fprintf(stderr,"recovery side %u differs at frame %u\n",side,frame); return 1;
                }
                suspended+=trace.back()[1]==visible && trace.back()[2]>1;
                on+=trace.back()[1]==visible; off+=trace.back()[1]==hidden;
            }
            if (!on || !off || !suspended || trace.back()[1]!=hidden || run.word(run.parent+W::DISPLAY_VAL)!=0 || (cpp && !gsp_native_find(visible)->calls)) {
                std::fprintf(stderr,"side %u cpp %d visible %u hidden %u pixels %u wake %08x mode %u time %u delay %u\n",
                             side,cpp,on,off,run.word(run.parent+W::DISPLAY_VAL),run.core.peek32(run.parent+P::PWAKE),
                             run.word(wrestler+eq::plyr::PLYRMODE),run.word(wrestler+eq::plyr::GETUP_TIME),
                             run.word(wrestler+eq::plyr::DELAY_METER));
                return 2;
            }
            if (!cpp) expected=std::move(trace);
        }
    }
    std::puts("Two 340-frame recovery meters matched through entry, display, hint and withdrawal");
    return 0;
}
