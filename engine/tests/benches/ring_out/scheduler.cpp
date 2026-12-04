#include "../screen_process.h"
#include <cstdlib>

namespace {
namespace W = wwf::eq::plyr;
namespace L = wwf::eq::lifebar_asm;
namespace G = wwf::eq::game;
using screen_bench::Process;

unsigned long probe_hits(const Process &run, const std::string &name)
{
    const auto report = run.core.native_report();
    const auto at = report.find(name);
    return at == std::string::npos ? 0 : std::strtoul(report.c_str() + at + name.size(), nullptr, 10);
}

uint32_t landing_task(Process &run, uint32_t fighter, uint32_t wake)
{
    for (auto slot = run.core.peek32(run.sym("ACTIVE")); slot; slot = run.core.peek32(slot))
        if (run.core.peek32(slot + screen_bench::P::PWAKE) == wake &&
            run.core.peek32(slot + screen_bench::P::PA9) == fighter)
            return slot;
    return 0;
}

int check_time_outside()
{
    constexpr auto second = wwf::eq::display::TSEC;
    enum Trial { wait, warning, awake_opponents, sleeping_opponents };
    for (auto trial : {wait, warning, awake_opponents, sleeping_opponents}) {
        const bool disqualify = trial == awake_opponents || trial == sleeping_opponents;
        std::vector<uint64_t> expected;
        for (bool cpp : {false, true}) {
            Process run;
            if (!run.init(cpp, true) || !run.core.load_state("match_loop.state")) return 2;
            const auto roster = run.sym("process_ptrs");
            const auto fighter = run.core.peek32(roster);
            if (!fighter) return 2;
            const auto health = run.sym("life_data") + L::PLT_LIFE;
            constexpr auto prompt = "ring-out (C++): get back in, dummy";
            constexpr auto penalty = "ring-out (C++): died of it: disqualified";
            constexpr auto launch = "ring-out: spawned from task data";
            const auto before = cpp ? probe_hits(run, launch) : 0;
            const auto time_limit = (disqualify ? 7u : 4u) * second;
            run.word(run.sym("ring_out_on"), disqualify);
            run.word(fighter + W::INRING, 1);
            run.word(fighter + W::RING_TIME, 0u - time_limit + (trial == wait ? 1 : 0));
            const auto initial_health = disqualify ? 1 : run.word(health);
            run.word(health, initial_health);
            for (unsigned i = 1; i < G::NUM_WRES; ++i) {
                const auto opponent = run.core.peek32(roster + 32 * i);
                if (!opponent) continue;
                if (trial == sleeping_opponents) {
                    run.word(opponent + W::RING_TIME, 0);
                    run.word(opponent + screen_bench::P::PTIME, 0x7000);
                } else {
                    run.word(opponent + W::RING_TIME, time_limit + 1);
                }
            }
            std::vector<uint64_t> trace;
            for (unsigned i = 0; i < (disqualify ? 8u : 1u); ++i) {
                if (!run.core.step({})) return 2;
                trace.push_back(run.core.game_hash());
                if (disqualify && !run.word(health)) break;
            }
            if (run.word(health) != (disqualify ? 0 : initial_health)) return cpp ? 1 : 2;
            if (!cpp) expected = trace;
            else if (trace != expected || run.core.used_virtual_cpu() ||
                     (trial != wait && !probe_hits(run, disqualify ? penalty : prompt)) ||
                     (probe_hits(run, launch) > before) != (trial != wait)) {
                std::fprintf(stderr, "ring-out clock trial %d\n", trial);
                return 1;
            }
        }
    }
    std::puts("Ring-out clock matched at the warning boundary and with awake and sleeping opponents");
    return 0;
}
}

int check_scheduler()
{
    constexpr auto snapshot = "ring_out_in_flight.state";
    constexpr auto in_flight_ticks = 3u;
    std::vector<uint64_t> expected;
    for (bool cpp : {false, true}) {
        Process run;
        if (!run.init(cpp, true) || !run.core.load_state("match_loop.state")) return 2;
        const auto fighter = run.core.peek32(run.sym("process_ptrs"));
        const auto health = run.sym("life_data") + L::PLT_LIFE;
        if (!fighter || !run.word(health) || !run.sym("__blk1141#kill_him")) return 2;
        const auto initial_health = run.word(health);
        const auto wake = run.sym("__blk1141#kill_him") - 0x10;
        run.word(run.sym("ring_out_on"), 1);
        run.word(fighter + W::INRING, 1);
        run.word(fighter + W::RING_TIME, 0);
        std::vector<uint64_t> trace;
        for (unsigned frame = 0; frame <= in_flight_ticks; ++frame) {
            const bool land = frame == in_flight_ticks;
            // Stop vertical movement so the landing task sees the requested height.
            run.core.poke32(fighter + W::OBJ_YVEL, 0);
            const auto ground = run.word(fighter + W::GROUND_Y);
            run.core.poke32(fighter + W::OBJ_YPOS, (land ? ground : ground + 15) << 16);
            if (!run.core.step({})) return 2;
            trace.push_back(run.core.game_hash());
            const auto slot = landing_task(run, fighter, wake);
            if (!land && (!slot || run.word(health) != initial_health)) {
                std::fprintf(stderr, "airborne: child %08x health %u/%u at tick %u\n", slot,
                             run.word(health), initial_health, frame);
                return cpp ? 1 : 2;
            }
            if (land && (slot || run.word(health) >= initial_health)) {
                std::fprintf(stderr, "landed: child %08x health %u/%u\n", slot, run.word(health), initial_health);
                return cpp ? 1 : 2;
            }
            if (!cpp && frame == in_flight_ticks - 1 && !run.core.save_state(snapshot)) return 2;
        }
        if (!cpp) expected = trace;
        else if (trace != expected || run.core.used_virtual_cpu() ||
                 !probe_hits(run, "ring-out: spawned from task data") ||
                 !probe_hits(run, "ring-out: resumed landing from task data")) return 1;
    }

    Process restored;
    if (!restored.init(true, true) || !restored.core.load_state(snapshot)) return 2;
    const auto fighter = restored.core.peek32(restored.sym("process_ptrs"));
    restored.core.poke32(fighter + W::OBJ_YVEL, 0);
    restored.core.poke32(fighter + W::OBJ_YPOS, restored.word(fighter + W::GROUND_Y) << 16);
    if (!restored.core.step({})) return 2;
    if (restored.core.game_hash() != expected.back() || restored.core.used_virtual_cpu() ||
        !probe_hits(restored, "ring-out: resumed landing from task data")) return 1;
    std::puts("Ring-out task spawned, waited and landed in the scheduler, including a restored original wake");
    return check_time_outside();
}
