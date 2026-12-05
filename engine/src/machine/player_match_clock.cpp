#include "game/match_clock.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
using namespace match_clock;

template<MatchClockWake Phase> int run_clock(gsp_t *c)
{
    const auto task = read_process_task(c);
    const auto next = advance_match_clock(c, Phase, task.slot, task.locals);
    if (!next) return 1;
    return sleep_task(c, A.prcslp, next->ticks, next->wake, next->locals);
}

template<bool Start> int run_depth(gsp_t *c)
{
    shift_lifebar_depth(c, Start);
    return sleep(c, LoopSleep{depth.sleeper}, 4, depth.loop);
}
}

bool refresh_match_clock(gsp_t *c, uint32_t slot, uint32_t palette)
{
    return refresh_clock_digits(c, slot, palette);
}

bool register_match_timer(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_match_timer(s);
    if (!error.empty()) return false;
    if (!register_native_entry(A.start, run_clock<MatchClockWake::start>, "match_timer (C++)") ||
        !register_native_entry(A.wake_started, run_clock<MatchClockWake::set_speed>, "match_timer (C++): started") ||
        !register_native_entry(A.wake_tick, run_clock<MatchClockWake::tick>, "match_timer (C++): tick")) {
        error = "cannot register match clock task";
        return false;
    }
    return true;
}

bool register_lifebar_depth(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_lifebar_depth(s);
    if (!error.empty()) return false;
    if (!register_native_entry(depth.start, run_depth<true>, "SHIFT_BARS_IN_Z") ||
        !register_native_entry(depth.loop, run_depth<false>, "SHIFT_BARS_IN_Z_MOTION")) {
        error = "cannot register life bar depth";
        return false;
    }
    return true;
}
} // namespace wwf::game
