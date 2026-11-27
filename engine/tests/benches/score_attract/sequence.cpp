#include "../screen_process.h"
#include "cpu/gsp.h"
#include <algorithm>

int check_sequence()
{
    using namespace screen_bench;
    for (unsigned mode : {0u,1u,2u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("show_hstd")) return 2;
            run.word(run.sym("PSTATUS"),0);
            run.core.poke32(run.sym("RAND"),0x1234567u+mode);
            const std::array<uint32_t,5> reveal{
                run.sym("ATTRACT::show_hstd.wake1"), run.sym("ATTRACT::JUST_WAIT_I.wake1"),
                run.sym("ATTRACT::JUST_WAIT.wake1"), run.sym("ATTRACT::JUST_WAIT.wake3"), run.sym("ATTRACT::JUST_WAIT.wake5")};
            const auto poll=run.sym("ATTRACT::__blk215.lp.wake");
            const std::array<uint32_t,2> rows{run.sym("ATTRACT::WAIT_ON_THOSE_BUTS_I.wake1"),run.sym("ATTRACT::WAIT_ON_THOSE_BUTS.wake1")};
            const std::array<uint32_t,2> pause{run.sym("ATTRACT::MORE_WAITING_I.wake"),run.sym("ATTRACT::MORE_WAITING.wake")};
            std::vector<Process::Tick> frames;
            unsigned seen=0;
            bool returned=false;
            for (unsigned i=0; i<8500; ++i) {
                const auto wake=run.core.peek32(run.parent+P::PWAKE);
                ArcadeInput in{};
                if (mode && wake==poll) in.player[mode-1]=BTN_PUNCH;
                if (mode==1 && (wake==rows[0] || wake==rows[1])) in.player[0]=BTN_PUNCH;
                if (mode==2 && (wake==pause[0] || wake==pause[1])) in.player[1]=BTN_KICK;
                if (!run.step(in,frames)) return 1;
                if (cpp && (i>=expected.size() || frames.back()!=expected[i])) {
                    std::fprintf(stderr,"show_hstd mode %u frame %u previous %08x wake %08x expected %08x\n",
                                 mode,i+1,wake,unsigned(frames.back()[1]),i<expected.size()?unsigned(expected[i][1]):0);
                    return 1;
                }
                for (unsigned stage=0; stage<reveal.size(); ++stage)
                    if (frames.back()[1]==reveal[stage]) seen |= 1u<<stage;
                uint32_t current=run.core.peek32(run.sym("ACTIVE"));
                while (current && current!=run.parent) current=run.core.peek32(current);
                if (!current) { returned=true; break; }
            }
            if (seen!=31 || !returned) {
                std::fprintf(stderr,"show_hstd mode %u saw %x returned %d frames %zu\n",mode,seen,returned,frames.size());
                return 2;
            }
            if (!cpp) expected=std::move(frames);
            else {
                auto entry=gsp_native_find(run.sym("show_hstd"));
                if (!entry || !entry->calls || frames.size()!=expected.size()) return 1;
                std::printf("show_hstd mode %u: all five pages and return, %zu frames matched\n",mode,frames.size());
            }
        }
    }
    return 0;
}
