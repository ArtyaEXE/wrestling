#include "../screen_process.h"
#include "cpu/gsp.h"

int check_title_lifetime()
{
    using namespace screen_bench;
    std::vector<Process::Tick> expected;
    for (bool cpp : {false,true}) {
        Process run;
        if (!run.init(cpp) || !run.restore("blink_font")) return 2;
        const auto list = run.sym("ram_lst"), sprite = run.core.peek32(run.sym("OBJLST"));
        if (!sprite) return 2;
        run.core.poke32(list,sprite);
        run.core.poke32(list+32,0);
        run.word(sprite + eq::display::OID,eq::game::TYPTEXT | eq::game::SUBMES1);
        const auto red = run.sym("LIFEBAR::__blk375.x2.wake"), white = run.sym("LIFEBAR::__blk375.x3.wake");
        std::vector<Process::Tick> trace;
        unsigned reds = 0, whites = 0;
        for (unsigned i = 0; i < 230; ++i) {
            if (!run.step({},trace)) return 2;
            if (cpp && trace.back() != expected[i]) return 1;
            if (trace.back()[1] == red && trace.back()[2] == 4) ++reds;
            if (trace.back()[1] == white && trace.back()[2] == 7) ++whites;
        }
        bool active = false;
        for (auto p = run.core.peek32(run.sym("ACTIVE")); p; p = run.core.peek32(p))
            if (p == run.parent) active = true;
        if (active || reds != 20 || whites != 20) {
            std::fprintf(stderr,"title active %d after %u red and %u white phases\n",active,reds,whites);
            return cpp ? 1 : 2;
        }
        if (!cpp) expected = std::move(trace);
        else if (!gsp_native_find(red)->calls || !gsp_native_find(white)->calls) return 1;
    }
    std::puts("All twenty title blink cycles and removal matched in the scheduler");
    return 0;
}
