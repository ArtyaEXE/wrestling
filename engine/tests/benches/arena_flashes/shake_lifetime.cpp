#include "../screen_process.h"
#include "cpu/gsp.h"
#include <cstdlib>

int check_shake_lifetime()
{
    using namespace screen_bench;
    uint32_t saved_parent = 0;
    constexpr unsigned snapshot_tick = 8;
    const char *snapshot = "active_screen_shake.state";
    for (bool managed : {false,true}) for (unsigned duration : {1u,9u,22u}) {
        std::vector<Process::Tick> expected;
        for (bool cpp : {false,true}) {
            Process run;
            if (!run.init(cpp,managed) || !run.restore("__blk111#shaker")) return 2;
            run.core.poke32(run.parent+P::PA10,duration);
            run.word(run.sym("__blk111#SHK_ON"),1);
            const auto wake=run.sym("UTIL::__blk111.table_ok.wake");
            unsigned offsets=0;
            std::vector<Process::Tick> trace;
            for (unsigned i=0; i<duration+4; ++i) {
                if (!run.step({},trace)) return 2;
                if (cpp && trace.back()!=expected[i]) return 1;
                if (trace.back()[1]==wake && trace.back()[2]==1) ++offsets;
                if (managed && !cpp && duration == 22 && i == snapshot_tick) {
                    if (trace.back()[1] != wake || !run.core.save_state(snapshot)) return 2;
                    saved_parent = run.parent;
                }
            }
            bool active=false;
            for (auto p=run.core.peek32(run.sym("ACTIVE")); p; p=run.core.peek32(p))
                if (p==run.parent) active=true;
            if (active || offsets!=duration || run.word(run.sym("__blk111#SHK_ON"))!=0) return cpp ? 1 : 2;
            if (!cpp) expected=std::move(trace);
            else {
                if (!gsp_native_find(wake)->calls) return 1;
                if (managed) {
                    const std::string label = "screen shake: resumed from task data";
                    const auto report = run.core.native_report();
                    const auto mark = report.find(label);
                    if (mark == std::string::npos || !std::strtoul(report.c_str() + mark + label.size(), nullptr, 10) ||
                        run.core.used_virtual_cpu()) return 1;
                }
            }
        }
    }
    if (!saved_parent) return 2;
    std::vector<Process::Tick> expected;
    for (bool cpp : {false,true}) {
        Process run;
        if (!run.init(cpp, true) || !run.core.load_state(snapshot)) return 2;
        run.parent = saved_parent;
        std::vector<Process::Tick> trace;
        for (unsigned i = snapshot_tick + 1; i < 22 + 4; ++i)
            if (!run.step({}, trace)) return 2;
        if (!cpp) expected = std::move(trace);
        else if (trace != expected || run.core.used_virtual_cpu()) return 1;
    }
    std::puts("Camera shakes matched through their last wake in both scheduler modes");
    std::puts("An original snapshot restored the active wave without CPU dispatch");
    return 0;
}
