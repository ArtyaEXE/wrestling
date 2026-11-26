#include "../screen_process.h"
#include "cpu/gsp.h"
#include "cmos_settings.h"
#include <algorithm>

int check_sequence()
{
    using namespace screen_bench;
    struct Case { unsigned loops, press, player; };
    for (const auto test : {Case{0,0,0}, Case{1,145,0}, Case{2,308,1}, Case{2,396,1}}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp) || !run.restore("DCS_LOGO")) return 2;
            std::string error;
            if (!cmos_set_adjust(run.core, eq::audit::ADJMUSIC, test.loops == 1, error)) return 2;
            run.word(run.sym("AMODE_LOOPS"), test.loops);
            run.word(run.sym("PSTATUS"), 0);
            run.core.poke32(run.sym("RAND"), 0xf0123456u + test.loops);
            const auto first = run.sym("ATTRACT::NO_BANG.wake"), last = run.sym("ATTRACT::FLASH_WHITE.wake3");
            const auto poll = run.sym("ATTRACT::loop_it.wake1"), final_poll = run.sym("ATTRACT::__blk215.lp.wake");
            bool began = false, rotated = false, flashed = false, waited = false, returned = false;
            std::vector<Process::Tick> frames;
            for (unsigned i = 1; i <= 520; ++i) {
                ArcadeInput in{};
                if (i == test.press) in.player[test.player] = BTN_PUNCH;
                if (!run.step(in, frames)) return 1;
                const auto wake = run.core.peek32(run.parent + P::PWAKE);
                began |= wake == first;
                rotated |= wake == poll;
                flashed |= wake == last;
                waited |= wake == final_poll;
                if (cpp && (frames.size() > expected.size() || frames.back() != expected[i-1])) {
                    std::fprintf(stderr,"DCS loops %u press %u frame %u wake %08x expected %08x\n",
                                 test.loops,test.press,i,wake,i<=expected.size()?unsigned(expected[i-1][1]):0);
                    return 1;
                }
                if (rotated) {
                    uint32_t p = run.core.peek32(run.sym("ACTIVE"));
                    while (p && p != run.parent) p = run.core.peek32(p);
                    if (!p) { returned = true; break; }
                }
            }
            const bool early = test.press == 145 || test.press == 308;
            if (!began || !rotated || flashed == early || waited == early || !returned) {
                std::fprintf(stderr,"DCS press %u milestones %d %d %d %d %d last wake %08x\n",
                             test.press,began,rotated,flashed,waited,returned,unsigned(frames.back()[1]));
                return 2;
            }
            if (!cpp) expected = std::move(frames);
            else {
                const auto hook = gsp_native_find(first);
                if (frames.size()!=expected.size() || !hook || !hook->calls) return 1;
            }
        }
    }
    return 0;
}
